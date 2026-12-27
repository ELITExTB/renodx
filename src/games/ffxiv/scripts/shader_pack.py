#!/usr/bin/env python3
"""Shared RXMP v2 shader pack utilities used by FFXIV offline pack builders.

Handles fxc discovery, in-memory DXBC disassembly via d3dcompiler_47.dll, cached fxc compilation,
Windows-LZMS compression via cabinet.dll, strict baseline pack validation, and atomic RXMP v2
archive writing matching src/games/ffxiv/shader_pack.hpp.
"""

import ctypes
import hashlib
import pathlib
import shutil
import struct
import subprocess
import zlib

PAK_MAGIC = b"RXMP"
PAK_VERSION = 2
PAK_ALGO_LZMS = 5  # COMPRESS_ALGORITHM_LZMS (Windows cabinet.dll)
PAK_MAX_ENTRIES = 65536
PAK_MIN_DXBC_BYTES = 32
PAK_MAX_PACK_BYTES = 256 * 1024 * 1024
PAK_MAX_UNCOMPRESSED_BYTES = 512 * 1024 * 1024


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
    return found
  sdk_root = pathlib.Path(r"C:\Program Files (x86)\Windows Kits\10\bin")
  if sdk_root.exists():
    for candidate in sorted(sdk_root.glob("10.*/x64/fxc.exe"), reverse=True):
      return str(candidate)
  return None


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


def HashDependencies(paths: list[pathlib.Path]) -> str:
  hasher = hashlib.sha256()
  for dep in paths:
    hasher.update(dep.read_bytes())
  return hasher.hexdigest()


def CompileCachedPs50(fxc_path: str, cache_dir: pathlib.Path, include_dir: pathlib.Path,
                      hash_str: str, include_hash: str, hlsl_source: str) -> tuple[bytes | None, str | None]:
  key = hashlib.sha256((include_hash + hlsl_source).encode("utf-8")).hexdigest()[:20]
  cso_path = cache_dir / f"{hash_str}_{key}.cso"
  if cso_path.exists():
    return cso_path.read_bytes(), None

  hlsl_path = cache_dir / f"{hash_str}_{key}.hlsl"
  hlsl_path.write_text(hlsl_source, encoding="utf-8")
  try:
    proc = subprocess.run(
        [fxc_path, "/nologo", "/T", "ps_5_0", "/E", "main", "/O3", "/I", str(include_dir),
         "/Fo", str(cso_path), str(hlsl_path)],
        capture_output=True,
        text=True,
    )
    if proc.returncode != 0 or not cso_path.exists():
      err = (proc.stderr or proc.stdout or "").strip().splitlines()
      return None, f"fxc: {'; '.join(err[:3])}"
    return cso_path.read_bytes(), None
  finally:
    hlsl_path.unlink(missing_ok=True)


def ReadExistingPakHashes(pak_path: pathlib.Path, allowed_flags: int,
                          accepted_versions: tuple[int, ...] = (1, PAK_VERSION)) -> set[int] | None:
  """Reads hash set from an existing .pak baseline.

  Returns None ONLY when pak_path does not exist. Any existing file that fails full header, CRC32,
  size-limit, contiguous-offset, or DXBC container validation raises ValueError so a damaged
  baseline can never silently disable the hash-removal guard.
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
  if (magic != PAK_MAGIC or ver not in accepted_versions or algo != PAK_ALGO_LZMS or flg != 0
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
    if dxbc[:4] != b"DXBC" or struct.unpack_from("<I", dxbc, 24)[0] != sz:
      raise ValueError(f"existing pack entry {i} (0x{h:08X}) failed DXBC container check")
    hashes.add(h)
    expected_offset += sz
  if expected_offset != blob_bytes:
    raise ValueError("existing pack payload does not match entry table coverage")
  return hashes


def WritePak(output_pak: pathlib.Path, results: list[tuple[int, int, bytes]]) -> tuple[int, int]:
  """Sorts (crc32, flags, dxbc_blob) entries, compresses with Windows LZMS, and writes atomically.

  Returns (uncompressed_bytes, total_file_bytes).
  """
  ordered = sorted(results, key=lambda item: item[0])
  table = bytearray()
  blobs = bytearray()
  offset = 0
  for crc32, flags, blob in ordered:
    if len(blob) < PAK_MIN_DXBC_BYTES or blob[:4] != b"DXBC":
      raise ValueError(f"entry 0x{crc32:08X} is not a valid DXBC container")
    table += struct.pack("<IIII", crc32, offset, len(blob), flags)
    blobs += blob
    offset += len(blob)

  uncompressed = bytes(table) + bytes(blobs)
  compressed = CompressLzms(uncompressed)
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
      0,
  )
  output_pak.parent.mkdir(parents=True, exist_ok=True)
  tmp_pak = output_pak.with_suffix(output_pak.suffix + ".tmp")
  tmp_pak.write_bytes(header + compressed)
  tmp_pak.replace(output_pak)
  return len(uncompressed), len(header) + len(compressed)
