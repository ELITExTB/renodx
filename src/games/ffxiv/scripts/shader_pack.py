#!/usr/bin/env python3
"""Shared RXMP v4 shader pack utilities used by FFXIV offline pack builders.

Handles fxc discovery, in-memory DXBC disassembly via d3dcompiler_47.dll, recursive include +
compiler-identity cache hashing, validated DXBC caching, Windows-LZMS compression via cabinet.dll,
strict baseline pack validation, and atomic RXMP v4 archive writing matching
src/games/ffxiv/core/shader_pack.hpp.

Versions (core/shader_pack_abi.hpp, shared by all packs, shown as "v<ABI>.<pack version>"):
  - ABI: the add-on only loads packs with its own ABI. It covers the ShaderInjectData fields the pack
    shaders read; the builders refuse to run when that list or an offset differs from the header, and
    the add-on doesn't compile when a listed field moved. The list comes from the sources (quick, but it
    can miss a field behind an unusual macro); every compiled shader is checked against it too.
      python shader_pack.py --check      compare the header with the sources
      python shader_pack.py --new-abi    raise the ABI, reset the pack version to 1, write the list
    Also raise it for what no check sees: other texture slots (t20/t21, t24) or contents, a field
    that means something else.
  - Pack version: raise kPackVersion by hand for new or changed shaders with the same ABI.
"""

import csv
import ctypes
import functools
import hashlib
import os
import pathlib
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

PAK_MAGIC = b"RXMP"
PAK_VERSION = 4
PAK_TYPE_MATERIALS = 1
PAK_TYPE_POINT_LIGHTS = 2
PAK_TYPE_PARALLAX = 3
PAK_ALGO_LZMS = 5  # COMPRESS_ALGORITHM_LZMS (Windows cabinet.dll)
PAK_MAX_ENTRIES = 65536
PAK_MIN_DXBC_BYTES = 32
PAK_HEADER_BYTES = 40
PAK_MAX_PACK_BYTES = 256 * 1024 * 1024
PAK_MAX_UNCOMPRESSED_BYTES = 512 * 1024 * 1024
CACHE_VERSION = b"rxmp-cache-v2\0"

SCRIPT_DIR = pathlib.Path(__file__).resolve().parent
GAME_DIR = SCRIPT_DIR.parent
# Outside the mod folder: CMake embeds every .cso it finds there.
CACHE_ROOT = GAME_DIR.parents[2] / "build" / "ffxiv-pack-cache"
ABI_HEADER = GAME_DIR / "core" / "shader_pack_abi.hpp"
# Everything the pack shaders are made of: the shared includes and the scripts with the HLSL they add.
ABI_INCLUDES = ("lighting/point_light_common.hlsli", "lighting/screen_space_shadows.hlsli", "ao/ao_bent_common.hlsli",
                "materials/parallax.hlsli")
ABI_SCRIPTS = ("generate_point_lights.py", "generate_from_asm.py", "build_material_pack.py",
               "build_parallax_pack.py")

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


def IncludeClosure(root_paths: list[pathlib.Path], include_dir: pathlib.Path) -> list[tuple[pathlib.Path, bytes]]:
  """The files and everything they #include, transitively, with their contents."""
  closure: list[tuple[pathlib.Path, bytes]] = []
  visited: set[pathlib.Path] = set()
  queue = [p.resolve() for p in root_paths]
  while queue:
    path = queue.pop(0)
    if path in visited or not path.is_file():
      continue
    visited.add(path)
    data = path.read_bytes()
    closure.append((path, data))
    for inc in _PAT_INCLUDE.findall(data.decode("utf-8", errors="replace")):
      # Resolve relative to the including file first, then fall back to include_dir (matches fxc /I).
      for base in (path.parent, include_dir):
        candidate = (base / inc).resolve()
        if candidate.is_file():
          if candidate not in visited:
            queue.append(candidate)
          break
  return closure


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

  for path, data in IncludeClosure(root_paths, include_dir):
    hasher.update(str(path).lower().encode("utf-8"))
    hasher.update(b"\0")
    hasher.update(data)
    hasher.update(b"\0")
  return hasher.hexdigest()


def InjectionOffsets(shared: str) -> dict[str, int]:
  """Byte offset of every ShaderInjectData field (only floats, so HLSL and C++ pack them the same).
  shared: shared.h without comments and line continuations."""
  body = re.search(r"struct ShaderInjectData \{(.*?)\};", shared, re.S)
  if body is None:
    raise ValueError("struct ShaderInjectData not found in shared.h")
  text = body.group(1)
  for name, param, expansion in re.findall(r"^[ \t]*#[ \t]*define[ \t]+(\w+)\((\w+)\)[ \t]+(.*)$", shared, re.M):
    def Expand(call: re.Match, param: str = param, expansion: str = expansion) -> str:
      return re.sub(rf"(?:##)?\b{param}\b(?:##)?|(?<=##){param}|{param}(?=##)", call.group(1), expansion).replace("##", "")
    text = re.sub(rf"\b{name}\((\w+)\)", Expand, text)
  offsets: dict[str, int] = {}
  for declaration in (d.strip() for d in text.split(";")):
    if not declaration:
      continue
    match = re.fullmatch(r"float\s+(\w+)", declaration)
    if match is None or match.group(1) in offsets:
      raise ValueError(f"can't read ShaderInjectData field: {declaration!r}")
    offsets[match.group(1)] = 4 * len(offsets)
  return offsets


def UsedInjectionFields() -> dict[str, int]:
  """The ShaderInjectData fields the pack shaders can read, with their offsets."""
  def Strip(source: str) -> str:
    source = re.sub(r"/\*.*?\*/", " ", source.replace("\\\r\n", " ").replace("\\\n", " "), flags=re.S)
    return re.sub(r"//[^\r\n]*", "", source)

  shared = Strip((GAME_DIR / "shared.h").read_text(encoding="utf-8"))
  sources = [(SCRIPT_DIR / name).read_text(encoding="utf-8") for name in ABI_SCRIPTS]
  missing = [name for name in ABI_INCLUDES if not (GAME_DIR / name).is_file()]
  if missing:
    raise ValueError(f"pack include(s) not found: {', '.join(missing)}")
  for path, data in IncludeClosure([GAME_DIR / name for name in ABI_INCLUDES], GAME_DIR):
    # RenoDX's own library reads the injection only in renodx::draw (draw.hlsl), which no pack uses.
    if path.name != "shared.h" and path.is_relative_to(GAME_DIR):
      sources.append(Strip(data.decode("utf-8", errors="replace")))
  text = "\n".join(sources)
  if "renodx::draw" in text:
    raise ValueError("the pack shaders use renodx::draw: its fields aren't followed, extend UsedInjectionFields")
  # Follow the macros (CUSTOM_X -> shader_injection.custom_x), also through other macros.
  macros = {name: body for name, body in
            re.findall(r"^[ \t]*#[ \t]*define[ \t]+(\w+)(?:\([^)]*\))?[ \t]+(.*)$", shared, re.M)}
  followed: set[str] = set()
  pending = set(re.findall(r"\b[A-Z]\w+\b", text)) & macros.keys()
  while pending:
    name = pending.pop()
    followed.add(name)
    text += "\n" + macros[name]
    pending |= (set(re.findall(r"\b[A-Z]\w+\b", macros[name])) & macros.keys()) - followed
  offsets = InjectionOffsets(shared)
  used = set(re.findall(r"\bshader_injection\s*\.\s*(\w+)", text))
  unknown = used - offsets.keys()
  if unknown:
    raise ValueError(f"unknown ShaderInjectData field(s): {', '.join(sorted(unknown))}")
  return {name: offset for name, offset in offsets.items() if name in used}


def RenderAbiHeader(abi: int, pack_version: int, fields: dict[str, int]) -> str:
  return ("// Versions of the external shader packs (renodx\\*.pak), shown as \"v<ABI>.<pack version>\".\n"
          "// The list is written by scripts/shader_pack.py --new-abi, see there when to raise which.\n"
          "#pragma once\n\n#include <cstddef>\n#include <cstdint>\n\n#include \"../shared.h\"\n\n"
          "namespace shader_pack {\n\n"
          "// The add-on only loads packs built for its ABI.\n"
          f"inline constexpr uint32_t kAbiVersion = {abi}u;\n"
          "// Of the packs built from this source. Older ones with the same ABI still work.\n"
          f"inline constexpr uint32_t kPackVersion = {pack_version}u;\n\n"
          "// The fields the pack shaders read. One moved (a new field before it) or changed: existing packs\n"
          "// would read wrong values. Add new fields after these, or run scripts/shader_pack.py --new-abi and\n"
          "// rebuild the packs.\n"
          + "".join(f"static_assert(offsetof(ShaderInjectData, {name}) == {offset}u, \"moved: packs would read it wrong, see above\");\n"
                    for name, offset in fields.items())
          + "\n}  // namespace shader_pack\n")


@functools.lru_cache(maxsize=1)
def ReadAbiHeader() -> tuple[int, int, dict[str, int]]:
  text = ABI_HEADER.read_text(encoding="utf-8")
  numbers = [re.findall(rf"^inline constexpr uint32_t {name} = (\d+)u;$", text, re.M)
             for name in ("kAbiVersion", "kPackVersion")]
  if any(len(found) != 1 or int(found[0]) == 0 for found in numbers):
    raise ValueError(f"can't read the versions in {ABI_HEADER.name}")
  fields = {name: int(offset) for name, offset in
            re.findall(r"^static_assert\(offsetof\(ShaderInjectData, (\w+)\) == (\d+)u,", text, re.M)}
  return int(numbers[0][0]), int(numbers[1][0]), fields


def CheckAbi() -> tuple[int, int]:
  """Returns (ABI, pack version) of shader_pack_abi.hpp; raises ValueError if its list is out of date."""
  abi, pack_version, listed = ReadAbiHeader()
  used = UsedInjectionFields()
  if listed != used:
    lines = []
    for name in sorted(listed.keys() | used.keys()):
      if listed.get(name) != used.get(name):
        lines.append(f"  {name}: {listed.get(name, 'not listed')} -> {used.get(name, 'not read any more')}")
    raise ValueError(f"the pack shaders' ShaderInjectData fields differ from {ABI_HEADER.name} (byte offsets):\n"
                     + "\n".join(lines)
                     + "\nMove new fields behind the listed ones in shared.h, or run "
                       "scripts/shader_pack.py --new-abi (then rebuild all packs and the add-on)")
  return abi, pack_version


def CheckInjectionReads(blob: bytes) -> str | None:
  """Error text if the compiled shader reads a setting (cb13) that shader_pack_abi.hpp doesn't list."""
  listed = {offset: name for name, offset in ReadAbiHeader()[2].items()}
  for line in DisassembleDxbc(blob).splitlines():
    if line.startswith("//") or "dcl_constantbuffer" in line:
      continue
    # A swizzle of several components counts all of them, also ones the instruction doesn't use.
    reads = re.findall(r"\bcb13\[(\d+)\]\.([xyzw]{1,4})\b", line, re.I)
    if len(reads) != len(re.findall(r"\bcb13\b", line, re.I)):
      return f"can't tell which setting this reads: {line.strip()}"
    for register, swizzle in reads:
      for component in swizzle:
        offset = int(register) * 16 + "xyzw".index(component) * 4
        if offset not in listed:
          return (f"reads ShaderInjectData byte {offset}, not listed in {ABI_HEADER.name} "
                  f"(UsedInjectionFields misses it): {line.strip()}")
  return None


def FindCandidates(cso_dir: pathlib.Path, cbuffer: str, texture: str) -> list[tuple[str, str]]:
  """(hash, path) of the dump's pixel shaders that bind both, sorted by hash.

  shaders_index.csv only saves reading the files it knows (the hash is the CRC32 of the content, so a
  row can't be outdated). Files it lacks, e.g. from a dump after a game patch, or whose row is
  incomplete (no or a broken .asm) are read themselves.
  Raises ValueError when a hash is indexed twice or an indexed candidate has no file.
  """
  indexed: dict[str, bool] = {}
  seen: set[str] = set()
  index_csv = cso_dir.parent / "shaders_index.csv"
  if index_csv.exists():
    with open(index_csv, newline="", encoding="utf-8", errors="replace") as f:
      for row in csv.DictReader(f):
        if row.get("type") != "ps":
          continue
        hash_str = "0x" + row["hash"].strip()[2:].upper()
        if hash_str in seen:
          raise ValueError(f"{hash_str} is twice in {index_csv.name}, run index_shaders.py again")
        seen.add(hash_str)
        # The instruction count is at the end of the .asm, so a truncated one has none.
        if all((row.get(column) or "").strip() for column in ("instructions", "cbuffers", "textures")):
          indexed[hash_str] = cbuffer in row["cbuffers"] and texture in row["textures"]
  files = {"0x" + p.name[2:10].upper(): p for p in cso_dir.glob("0x*.ps_5_0.cso")}
  missing = sorted(h for h, matches in indexed.items() if matches and h not in files)
  if missing:
    raise ValueError(f"{len(missing)} shader(s) in {index_csv.name} have no .cso in the dump: {', '.join(missing[:20])}")
  unindexed = files.keys() - indexed.keys()
  if unindexed:
    print(f"{len(unindexed)} pixel shader(s) not (completely) in {index_csv.name}, reading them...", flush=True)
  candidates = []
  for hash_str, path in sorted(files.items()):
    if hash_str in unindexed:
      raw = path.read_bytes()
      matches = cbuffer.encode() in raw and texture.encode() in raw
    else:
      matches = indexed[hash_str]
    if matches:
      candidates.append((hash_str, str(path)))
  return candidates


def CompileCachedPs50(fxc_path: str, cache_dir: pathlib.Path, include_dir: pathlib.Path,
                      hash_str: str, include_hash: str, hlsl_source: str) -> tuple[bytes | None, str | None]:
  key = hashlib.sha256((include_hash + hlsl_source).encode("utf-8")).hexdigest()[:20]
  cso_path = cache_dir / f"{hash_str}_{key}.cso"
  if cso_path.exists():
    cached = cso_path.read_bytes()
    if IsValidDxbc(cached):
      error = CheckInjectionReads(cached)
      return (None, error) if error else (cached, None)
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
    error = CheckInjectionReads(blob)
    if error:
      return None, error
    tmp_cso_path.replace(cso_path)
    return blob, None
  finally:
    hlsl_path.unlink(missing_ok=True)
    tmp_cso_path.unlink(missing_ok=True)


def ReadExistingPakHashes(pak_path: pathlib.Path, expected_type: int, allowed_flags: int,
                          accepted_versions: tuple[int, ...] = (1, 2, 3, PAK_VERSION)) -> set[int] | None:
  """Reads hash set from an existing .pak baseline.

  Returns None ONLY when pak_path does not exist. Any existing file that fails full header, pack
  type (since v3), CRC32, size-limit, contiguous-offset, or DXBC container validation raises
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
  comp = raw[PAK_HEADER_BYTES if ver >= 4 else 32 :]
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


def InstalledPackHashes() -> dict[str, set[str]]:
  """The shader hashes of the packs in build/Release/renodx by family; warns when one is missing."""
  families = {}
  for family, file_name, pack_type in (("point light", "ffxiv-point-lights.pak", PAK_TYPE_POINT_LIGHTS),
                                       ("material", "ffxiv-materials.pak", PAK_TYPE_MATERIALS),
                                       ("parallax", "ffxiv-parallax.pak", PAK_TYPE_PARALLAX)):
    path = GAME_DIR.parents[2] / "build" / "Release" / "renodx" / file_name
    try:
      hashes = ReadExistingPakHashes(path, pack_type, 0xFFFFFFFF)
      problem = "not found"
    except ValueError as error:
      hashes = None
      problem = str(error)
    if hashes is None:
      print(f"warning: {path}: {problem}; the {family} shaders of the pack are left out", file=sys.stderr)
    families[family] = {f"0x{shader_hash:08X}" for shader_hash in hashes or ()}
  return families


def WritePak(output_pak: pathlib.Path, results: list[tuple[int, int, bytes]],
             pack_type: int, allowed_flags: int, versions: tuple[int, int]) -> tuple[int, int]:
  """Validates every entry against loader invariants, compresses with LZMS, and writes atomically.

  versions: (ABI, pack version) from CheckAbi(). Returns (uncompressed_bytes, total_file_bytes).
  """
  if not (1 <= len(results) <= PAK_MAX_ENTRIES):
    raise ValueError(f"entry count {len(results)} out of valid range 1..{PAK_MAX_ENTRIES}")
  if pack_type == 0:
    raise ValueError("pack_type must be non-zero")
  if min(versions) < 1:
    raise ValueError(f"invalid pack versions {versions}")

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
  total_bytes = PAK_HEADER_BYTES + len(compressed)
  if total_bytes > PAK_MAX_PACK_BYTES:
    raise ValueError(f"compressed pack ({total_bytes} bytes) exceeds limit {PAK_MAX_PACK_BYTES}")
  payload_crc = zlib.crc32(compressed) & 0xFFFFFFFF

  header = struct.pack(
      "<4sIIIIIIIII",
      PAK_MAGIC,
      PAK_VERSION,
      len(ordered),
      PAK_ALGO_LZMS,
      len(uncompressed),
      len(compressed),
      payload_crc,
      pack_type,
      *versions,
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


def main() -> int:
  if sys.argv[1:] not in (["--check"], ["--new-abi"]):
    print(__doc__)
    return 1
  try:
    if sys.argv[1] == "--check":
      print("OK: v{}.{}".format(*CheckAbi()))
      return 0
    abi, _, listed = ReadAbiHeader()
    used = UsedInjectionFields()
  except ValueError as e:
    print(f"error: {e}", file=sys.stderr)
    return 1
  ABI_HEADER.write_text(RenderAbiHeader(abi + 1, 1, used), encoding="utf-8")
  print(f"{ABI_HEADER.name}: ABI {abi} -> {abi + 1}, {len(used)} fields (was {len(listed)}). "
        "Rebuild all packs and the add-on.")
  return 0


if __name__ == "__main__":
  sys.exit(main())
