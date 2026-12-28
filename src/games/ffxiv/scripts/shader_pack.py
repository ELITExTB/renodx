#!/usr/bin/env python3
"""Shared RXMP v3 shader pack utilities used by FFXIV offline pack builders.

Handles fxc discovery, in-memory DXBC disassembly via d3dcompiler_47.dll, recursive include +
compiler-identity cache hashing, validated DXBC caching, Windows-LZMS compression via cabinet.dll,
strict baseline pack validation, and atomic RXMP v3 archive writing (with explicit pack_type in
header.flags) matching src/games/ffxiv/shader_pack.hpp.
"""

import ctypes
import hashlib
import os
import pathlib
import re
import shutil
import struct
import subprocess
import tempfile
import zlib

PAK_MAGIC = b"RXMP"
PAK_VERSION = 3
PAK_TYPE_MATERIALS = 1
PAK_TYPE_POINT_LIGHTS = 2
PAK_ALGO_LZMS = 5  # COMPRESS_ALGORITHM_LZMS (Windows cabinet.dll)
PAK_MAX_ENTRIES = 65536
PAK_MIN_DXBC_BYTES = 32
PAK_MAX_PACK_BYTES = 256 * 1024 * 1024
PAK_MAX_UNCOMPRESSED_BYTES = 512 * 1024 * 1024
CACHE_VERSION = b"rxmp-cache-v2\0"

_PAT_INCLUDE = re.compile(r'^\s*#\s*include\s+"([^"]+)"', re.MULTILINE)


class _ID3DBlobVtbl(ctypes.Structure):
  _fields_ = [
      ("QueryInterface", ctypes.c_void_p),
      ("AddRef", ctypes.c_void_p),
      ("Release", ctypes.CFUNCTYPE(ctypes.c_ulong, ctypes.c_void_p)),
      ("GetBufferPointer", ctypes.CFUNCTYPE(ctypes.c_void_p, ctypes.c_void_p)),
      ("GetBufferSize", ctypes.CFUNCTYPE(ctypes.c_size_t, ctypes.c_void_p)),
  ]


class _ID3DBlob(ctypes.Structure):
  _fields_ = [("lpVtbl", ctypes.POINTER(_ID3DBlobVtbl))]


_D3DCOMPILER_DLL = None


def FindFxc() -> str | None:
  found = shutil.which("fxc.exe") or shutil.which("fxc")
  if found:
    return str(pathlib.Path(found).resolve())
  sdk_root = pathlib.Path(r"C:\Program Files (x86)\Windows Kits\10\bin")
  if sdk_root.exists():
    for candidate in sorted(sdk_root.glob("10.*/x64/fxc.exe"), reverse=True):
      return str(candidate.resolve())
  return None


def ResolveFxc(explicit: str | None) -> str:
  """Resolves an explicit --fxc path/name (or auto-discovers fxc.exe) to an absolute file path."""
  if explicit is not None:
    candidate = pathlib.Path(explicit)
    if candidate.is_file():
      return str(candidate.resolve())
    found = shutil.which(explicit)
    if found and pathlib.Path(found).is_file():
      return str(pathlib.Path(found).resolve())
    raise ValueError(f"fxc compiler not found: {explicit}")
  found = FindFxc()
  if not found:
    raise ValueError("fxc.exe not found (pass --fxc)")
  return found


def IsValidDxbc(blob: bytes) -> bool:
  if len(blob) < PAK_MIN_DXBC_BYTES or blob[:4] != b"DXBC":
    return False
  return struct.unpack_from("<I", blob, 24)[0] == len(blob)


def DisassembleDxbc(cso_bytes: bytes) -> str:
  """Disassembles CRC-verified DXBC bytes in memory via d3dcompiler_47.dll (D3DDisassemble)."""
  global _D3DCOMPILER_DLL
  if _D3DCOMPILER_DLL is None:
    _D3DCOMPILER_DLL = ctypes.WinDLL("d3dcompiler_47.dll")
    _D3DCOMPILER_DLL.D3DDisassemble.argtypes = [
        ctypes.c_void_p,
        ctypes.c_size_t,
        ctypes.c_uint,
        ctypes.c_char_p,
        ctypes.POINTER(ctypes.POINTER(_ID3DBlob)),
    ]
    _D3DCOMPILER_DLL.D3DDisassemble.restype = ctypes.c_long
  blob = ctypes.POINTER(_ID3DBlob)()
  hr = _D3DCOMPILER_DLL.D3DDisassemble(cso_bytes, len(cso_bytes), 0, None, ctypes.byref(blob))
  if hr != 0 or not blob:
    raise RuntimeError(f"D3DDisassemble failed with HRESULT 0x{hr & 0xFFFFFFFF:08X}")
  try:
    vt = blob.contents.lpVtbl.contents
    ptr = vt.GetBufferPointer(blob)
    sz = vt.GetBufferSize(blob)
    return ctypes.string_at(ptr, sz).decode("utf-8", errors="replace").rstrip("\x00")
  finally:
    blob.contents.lpVtbl.contents.Release(blob)


def CompressLzms(raw: bytes) -> bytes:
  cab = ctypes.windll.cabinet
  comp = ctypes.c_void_p()
  if not cab.CreateCompressor(PAK_ALGO_LZMS, None, ctypes.byref(comp)):
    raise RuntimeError("cabinet.dll CreateCompressor(LZMS) failed")
  try:
    needed = ctypes.c_size_t(0)
    cab.Compress(comp, raw, len(raw), None, 0, ctypes.byref(needed))
    if needed.value == 0:
      raise RuntimeError("cabinet.dll Compress size query returned 0")
    buf = ctypes.create_string_buffer(needed.value)
    written = ctypes.c_size_t(0)
    if not cab.Compress(comp, raw, len(raw), buf, needed.value, ctypes.byref(written)):
      raise RuntimeError("cabinet.dll Compress(LZMS) failed")
    return buf.raw[:written.value]
  finally:
    cab.CloseCompressor(comp)


def HashDependencies(root_paths: list[pathlib.Path], include_dir: pathlib.Path,
                     fxc_path: str | None = None) -> str:
  """Hashes cache version, compiler binary identity, and the full transitive #include closure."""
  hasher = hashlib.sha256()
  hasher.update(CACHE_VERSION)
  if fxc_path:
    fxc = pathlib.Path(fxc_path)
    if not fxc.is_file():
      raise ValueError(f"fxc compiler path does not exist: {fxc_path}")
    hasher.update(b"fxc\0")
    hasher.update(fxc.read_bytes())

  visited: set[pathlib.Path] = set()
  queue = [p.resolve() for p in root_paths]
  while queue:
    path = queue.pop(0)
    if path in visited or not path.is_file():
      continue
    visited.add(path)
    data = path.read_bytes()
    hasher.update(str(path).lower().encode("utf-8"))
    hasher.update(b"\0")
    hasher.update(data)
    hasher.update(b"\0")
    text = data.decode("utf-8", errors="replace")
    for inc in _PAT_INCLUDE.findall(text):
      # Resolve relative to the including file first, then fall back to include_dir (matches fxc /I).
      for base in (path.parent, include_dir):
        candidate = (base / inc).resolve()
        if candidate.is_file():
          if candidate not in visited:
            queue.append(candidate)
          break
  return hasher.hexdigest()


def CompileCachedPs50(fxc_path: str, cache_dir: pathlib.Path, include_dir: pathlib.Path,
                      hash_str: str, include_hash: str, hlsl_source: str) -> tuple[bytes | None, str | None]:
  key = hashlib.sha256((include_hash + hlsl_source).encode("utf-8")).hexdigest()[:20]
  cso_path = cache_dir / f"{hash_str}_{key}.cso"
  if cso_path.exists():
    cached = cso_path.read_bytes()
    if IsValidDxbc(cached):
      return cached, None
    cso_path.unlink(missing_ok=True)

  hlsl_path = cache_dir / f"{hash_str}_{key}.{os.getpid()}.hlsl"
  tmp_cso_path = cache_dir / f"{hash_str}_{key}.{os.getpid()}.cso.tmp"
  hlsl_path.write_text(hlsl_source, encoding="utf-8")
  try:
    proc = subprocess.run(
        [fxc_path, "/nologo", "/T", "ps_5_0", "/E", "main", "/O3", "/I", str(include_dir),
         "/Fo", str(tmp_cso_path), str(hlsl_path)],
        capture_output=True,
        text=True,
    )
    if proc.returncode != 0 or not tmp_cso_path.exists():
      err = (proc.stderr or proc.stdout or "").strip().splitlines()
      return None, f"fxc: {'; '.join(err[:3])}"
    blob = tmp_cso_path.read_bytes()
    if not IsValidDxbc(blob):
      return None, "fxc produced invalid or truncated DXBC output"
    tmp_cso_path.replace(cso_path)
    return blob, None
  finally:
    hlsl_path.unlink(missing_ok=True)
    tmp_cso_path.unlink(missing_ok=True)


def ReadExistingPakHashes(pak_path: pathlib.Path, expected_type: int, allowed_flags: int,
                          accepted_versions: tuple[int, ...] = (1, 2, PAK_VERSION)) -> set[int] | None:
  """Reads hash set from an existing .pak baseline.

  Returns None ONLY when pak_path does not exist. Any existing file that fails full header, pack
  type (for v3), CRC32, size-limit, contiguous-offset, or DXBC container validation raises
  ValueError so a damaged or mismatched baseline can never silently disable the hash-removal guard.
  """
  if not pak_path.exists():
    return None
  if not pak_path.is_file():
    raise ValueError(f"existing pack path is not a regular file: {pak_path}")
  file_size = pak_path.stat().st_size
  if file_size < 32 or file_size > PAK_MAX_PACK_BYTES:
    raise ValueError(f"existing pack has invalid file size ({file_size} bytes)")
  raw = pak_path.read_bytes()
  magic, ver, cnt, algo, usz, csz, crc, flg = struct.unpack_from("<4sIIIIIII", raw, 0)
  comp = raw[32:]
  expected_header_flags = expected_type if ver >= 3 else 0
  if (magic != PAK_MAGIC or ver not in accepted_versions or algo != PAK_ALGO_LZMS
      or flg != expected_header_flags
      or cnt == 0 or cnt > PAK_MAX_ENTRIES
      or usz > PAK_MAX_UNCOMPRESSED_BYTES or usz < cnt * (16 + PAK_MIN_DXBC_BYTES)
      or len(comp) != csz):
    raise ValueError("existing pack header failed validation")
  if (zlib.crc32(comp) & 0xFFFFFFFF) != crc:
    raise ValueError("existing pack CRC32 mismatch")
  cab = ctypes.windll.cabinet
  decomp = ctypes.c_void_p()
  if not cab.CreateDecompressor(PAK_ALGO_LZMS, None, ctypes.byref(decomp)):
    raise ValueError("cabinet.dll CreateDecompressor failed while reading existing pack")
  try:
    buf = ctypes.create_string_buffer(usz)
    out = ctypes.c_size_t(0)
    if not cab.Decompress(decomp, comp, len(comp), buf, usz, ctypes.byref(out)) or out.value != usz:
      raise ValueError("existing pack LZMS decompression failed")
    data = buf.raw
  finally:
    cab.CloseDecompressor(decomp)

  table_bytes = cnt * 16
  blob_bytes = usz - table_bytes
  hashes: set[int] = set()
  expected_offset = 0
  for i in range(cnt):
    h, off, sz, ef = struct.unpack_from("<IIII", data, i * 16)
    if (h == 0 or h in hashes or (ef & ~allowed_flags) != 0
        or off != expected_offset or sz < PAK_MIN_DXBC_BYTES or sz > blob_bytes - off):
      raise ValueError(f"existing pack entry {i} failed index validation")
    dxbc = data[table_bytes + off : table_bytes + off + sz]
    if not IsValidDxbc(dxbc):
      raise ValueError(f"existing pack entry {i} (0x{h:08X}) failed DXBC container check")
    hashes.add(h)
    expected_offset += sz
  if expected_offset != blob_bytes:
    raise ValueError("existing pack payload does not match entry table coverage")
  return hashes


def WritePak(output_pak: pathlib.Path, results: list[tuple[int, int, bytes]],
             pack_type: int, allowed_flags: int) -> tuple[int, int]:
  """Validates every entry against loader invariants, compresses with LZMS, and writes atomically.

  Returns (uncompressed_bytes, total_file_bytes).
  """
  if not (1 <= len(results) <= PAK_MAX_ENTRIES):
    raise ValueError(f"entry count {len(results)} out of valid range 1..{PAK_MAX_ENTRIES}")
  if pack_type == 0:
    raise ValueError("pack_type must be non-zero")

  ordered = sorted(results, key=lambda item: item[0])
  table = bytearray()
  blobs = bytearray()
  seen: set[int] = set()
  offset = 0
  for crc32, flags, blob in ordered:
    if crc32 == 0 or crc32 in seen:
      raise ValueError(f"invalid or duplicate shader hash 0x{crc32:08X}")
    if (flags & ~allowed_flags) != 0:
      raise ValueError(f"disallowed flags 0x{flags:X} on shader 0x{crc32:08X}")
    if not IsValidDxbc(blob):
      raise ValueError(f"entry 0x{crc32:08X} failed DXBC header/size check")
    seen.add(crc32)
    table += struct.pack("<IIII", crc32, offset, len(blob), flags)
    blobs += blob
    offset += len(blob)

  uncompressed = bytes(table) + bytes(blobs)
  if len(uncompressed) > PAK_MAX_UNCOMPRESSED_BYTES:
    raise ValueError(f"uncompressed payload ({len(uncompressed)} bytes) exceeds limit {PAK_MAX_UNCOMPRESSED_BYTES}")
  compressed = CompressLzms(uncompressed)
  total_bytes = 32 + len(compressed)
  if total_bytes > PAK_MAX_PACK_BYTES:
    raise ValueError(f"compressed pack ({total_bytes} bytes) exceeds limit {PAK_MAX_PACK_BYTES}")
  payload_crc = zlib.crc32(compressed) & 0xFFFFFFFF

  header = struct.pack(
      "<4sIIIIIII",
      PAK_MAGIC,
      PAK_VERSION,
      len(ordered),
      PAK_ALGO_LZMS,
      len(uncompressed),
      len(compressed),
      payload_crc,
      pack_type,
  )
  output_pak.parent.mkdir(parents=True, exist_ok=True)
  tmp_path = None
  try:
    with tempfile.NamedTemporaryFile(
        dir=output_pak.parent, prefix=output_pak.name + ".", suffix=".tmp", delete=False
    ) as tmp:
      tmp_path = pathlib.Path(tmp.name)
      tmp.write(header)
      tmp.write(compressed)
    tmp_path.replace(output_pak)
    tmp_path = None
  finally:
    if tmp_path is not None:
      tmp_path.unlink(missing_ok=True)
  return len(uncompressed), total_bytes
