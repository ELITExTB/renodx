#!/usr/bin/env python3
"""Builds the external compressed point/spot/area light shader pack (renodx/ffxiv-point-lights.pak).

Disassembles every CRC32-verified light pre-pass local light shader (excluding the 8 hand-ported
suns and the 14 shadowless sun variants kept embedded in point_lights.hpp) in memory via
d3dcompiler_47.dll, translates it with bit-exact DXBC literals via asm_to_hlsl.py, wraps it via
generate_point_lights.Generate() (diffuse BRDF, point light specular scaling, contact shadows,
sky-free AO `.y` read), compiles all variants in parallel with fxc.exe, and packs the DXBC
bytecodes into a single Windows-LZMS compressed RXMP v4 archive read at startup by
light_prepass.hpp / shader_pack.hpp.

The lights that sample the AO (g_SamplerOcclusion) are found in the original disassembly and marked in
the pack (PAK_FLAG_SAMPLES_AO): the add-on replaces them while Sky Occlusion is on. They are compared
with point_light_ao_hashes.txt, so an incomplete dump can't make a pack that leaves lamps darkened. If
they differ (a game patch), nothing is written; check the changes, --update-ao-list accepts them.

Usage:
  python build_point_light_pack.py <cso or asm folder> <output pak> [--dry-run] [--fxc <path>] [--cache <dir>] [--jobs <N>] [--allow-removals] [--update-ao-list]
"""

import argparse
import concurrent.futures
import csv
import os
import pathlib
import re
import sys
import time
import zlib

SCRIPT_DIR = pathlib.Path(__file__).resolve().parent
GAME_DIR = SCRIPT_DIR.parent
sys.path.insert(0, str(SCRIPT_DIR))
import asm_to_hlsl
import generate_point_lights
import shader_pack

PAK_FLAG_SAMPLES_AO = 1
PAK_KNOWN_FLAGS = PAK_FLAG_SAMPLES_AO
AO_LIST = SCRIPT_DIR / "point_light_ao_hashes.txt"


def SamplesOcclusion(asm_text: str) -> bool:
  """The original shader samples g_SamplerOcclusion (bound and used by a sample instruction)."""
  binding = re.search(r"^//\s+g_SamplerOcclusion(?:\.T)?\s+texture\s+\S+\s+\S+\s+t(\d+)", asm_text, re.M)
  return binding is not None and re.search(
      rf"^\s*(?:\d+:\s*)?sample\S*\s[^\n]*\bt{binding.group(1)}\.", asm_text, re.M) is not None


def RenderAoList(hashes: list[int]) -> str:
  return ("# Lights that sample g_SamplerOcclusion. Written by build_point_light_pack.py --update-ao-list.\n"
          + "".join(f"0x{h:08X}\n" for h in hashes))


def ProcessOne(
    args: tuple[str, str, set[str], str | None, str | None, str, bool]
) -> tuple[str, bool, bytes | None, str | None, bool]:
  """Returns (hash_str, matched, blob_or_none, error_or_none, samples_ao).

  matched=False means the candidate is a sun/non-point-light shader (cleanly skipped).
  """
  hash_str, cso_path_str, hand_ported, fxc_path, cache_dir_str, include_hash, dry_run = args
  cso_path_in = pathlib.Path(cso_path_str)
  if not cso_path_in.exists():
    return (hash_str, False, None, f"missing DXBC binary {cso_path_in}", False)
  cso_bytes = cso_path_in.read_bytes()
  expected_crc = int(hash_str, 16)
  actual_crc = zlib.crc32(cso_bytes) & 0xFFFFFFFF
  if actual_crc != expected_crc:
    return (hash_str, False, None, f"CSO CRC32 mismatch: file={hash_str} actual=0x{actual_crc:08X}", False)
  try:
    asm_text = shader_pack.DisassembleDxbc(cso_bytes)
    if "dcl_output o1" not in asm_text or "g_SamplerGBuffer" not in asm_text:
      return (hash_str, False, None, None, False)
    if generate_point_lights.SUN_MARKERS.search(asm_text):
      return (hash_str, False, None, None, False)
    hlsl = asm_to_hlsl.TranslateText(asm_text, cso_path_in.name, cso_bytes=cso_bytes)
    if generate_point_lights.IsShadowlessSun(hlsl) and hash_str not in hand_ported:
      return (hash_str, False, None, None, False)
    samples_ao = SamplesOcclusion(asm_text)
    if not generate_point_lights.IsLightShader(hlsl):
      if samples_ao:
        return (hash_str, False, None, "samples the AO but isn't recognized as a light", True)
      return (hash_str, False, None, None, False)
    wrapped = generate_point_lights.Generate(hlsl, sun=False)
    if wrapped is None:
      return (hash_str, True, None, "generate_point_lights.Generate() returned None", samples_ao)
    # Every AO read must be the one without sky occlusion (.y), exactly in the shaders that have one.
    ao_reads = re.findall(r"g_SamplerOcclusion_T\.Sample\w*\([^;]*\)(\.\w+)?;", wrapped)
    if bool(ao_reads) != samples_ao or any(swizzle != ".y" for swizzle in ao_reads):
      return (hash_str, True, None, f"AO reads not rewritten to .y (found {ao_reads or 'none'})", samples_ao)
  except Exception as e:
    return (hash_str, True, None, f"wrap: {e}", False)

  # Normalize relative includes from point_lights/*.hlsl so fxc compiles directly against GAME_DIR.
  wrapped = wrapped.replace('#include "../', '#include "')
  if dry_run:
    return (hash_str, True, b"", None, samples_ao)

  blob, err = shader_pack.CompileCachedPs50(
      fxc_path, pathlib.Path(cache_dir_str), GAME_DIR, hash_str, include_hash, wrapped)
  return (hash_str, True, blob, err, samples_ao)


def main() -> int:
  parser = argparse.ArgumentParser(description=__doc__)
  parser.add_argument("source_dir", type=pathlib.Path, help="Dump cso/ or asm/ folder")
  parser.add_argument("output_pak", type=pathlib.Path, help="Output .pak path (e.g. renodx/ffxiv-point-lights.pak)")
  parser.add_argument("--dry-run", action="store_true", help="Translate and wrap all shaders without running fxc")
  parser.add_argument("--fxc", type=str, default=None, help="Path to fxc.exe")
  parser.add_argument("--cache", type=pathlib.Path, default=None, help="Cache directory for compiled .cso files")
  parser.add_argument("--jobs", type=int, default=os.cpu_count() or 8, help="Parallel worker processes")
  parser.add_argument("--allow-removals", action="store_true",
                      help="Allow replacing an existing .pak even when hashes from the previous pack are missing")
  parser.add_argument("--update-ao-list", action="store_true",
                      help=f"Accept changed AO-reading lights and write {AO_LIST.name}")
  args = parser.parse_args()

  fxc_path = None
  if not args.dry_run:
    try:
      fxc_path = shader_pack.ResolveFxc(args.fxc)
    except ValueError as e:
      print(f"error: {e}", file=sys.stderr)
      return 1

  try:
    versions = shader_pack.CheckAbi()
  except ValueError as e:
    print(f"aborted: {e}", file=sys.stderr)
    return 1

  cso_dir = args.source_dir if args.source_dir.name.lower() == "cso" else (args.source_dir.parent / "cso")
  if not cso_dir.is_dir():
    print(f"error: DXBC cso folder not found at {cso_dir}", file=sys.stderr)
    return 1

  t0 = time.perf_counter()
  candidates = []
  discovery_errors: list[str] = []
  seen_hashes: set[str] = set()
  index_csv = cso_dir.parent / "shaders_index.csv"
  if index_csv.exists():
    with open(index_csv, newline="", encoding="utf-8", errors="replace") as f:
      for row in csv.DictReader(f):
        if (row.get("type") == "ps" and "g_LightParam" in row.get("cbuffers", "")
            and "g_SamplerDepth" in row.get("textures", "")):
          hash_str = row["hash"].upper().replace("0X", "0x")
          if hash_str in seen_hashes:
            discovery_errors.append(f"{hash_str}: duplicate entry in shaders_index.csv")
            continue
          seen_hashes.add(hash_str)
          cso_path = cso_dir / f"{hash_str}.ps_5_0.cso"
          if not cso_path.exists():
            discovery_errors.append(f"{hash_str}: indexed in shaders_index.csv but missing {cso_path}")
            continue
          candidates.append((hash_str, str(cso_path)))
    candidates.sort(key=lambda item: item[0])
  else:
    for cso_path in sorted(cso_dir.glob("0x*.ps_5_0.cso"), key=lambda p: p.name.upper()):
      hash_str = "0x" + cso_path.name[2:10].upper()
      raw = cso_path.read_bytes()
      if b"g_LightParam" not in raw or b"g_SamplerDepth" not in raw:
        continue
      if hash_str in seen_hashes:
        discovery_errors.append(f"{hash_str}: duplicate CSO file")
        continue
      seen_hashes.add(hash_str)
      candidates.append((hash_str, str(cso_path)))

  if discovery_errors:
    print(f"aborted: {len(discovery_errors)} dump consistency error(s):", file=sys.stderr)
    for line in discovery_errors[:20]:
      print("  " + line, file=sys.stderr)
    return 1

  if not candidates:
    print("error: no g_LightParam candidate shaders found in cso folder", file=sys.stderr)
    return 1

  try:
    existing_hashes = shader_pack.ReadExistingPakHashes(
        args.output_pak, shader_pack.PAK_TYPE_POINT_LIGHTS, PAK_KNOWN_FLAGS, accepted_versions=(2, 3, 4))
  except ValueError as e:
    if not args.allow_removals:
      print(f"aborted: existing baseline {args.output_pak} is invalid ({e}); "
            f"pass --allow-removals to rebuild from scratch", file=sys.stderr)
      return 1
    existing_hashes = None

  hand_ported = {re.search(r"0x[0-9A-F]{8}", p.name).group(0) for p in GAME_DIR.glob("*_0x*.ps_5_0.hlsl")}
  include_hash = shader_pack.HashDependencies([
      GAME_DIR / "point_light_common.hlsli",
      GAME_DIR / "diffuse_brdf.hlsli",
      GAME_DIR / "screen_space_shadows.hlsli",
      GAME_DIR / "shared.h",
  ], GAME_DIR, fxc_path)
  cache_dir = args.cache or (GAME_DIR / ".point_light_pack_cache")
  if not args.dry_run:
    cache_dir.mkdir(parents=True, exist_ok=True)

  work = [(h, p, hand_ported, fxc_path, str(cache_dir), include_hash, args.dry_run) for h, p in candidates]
  results: list[tuple[int, int, bytes]] = []
  errors: list[str] = []
  ao_hashes: list[int] = []

  print(f"{'Dry-running' if args.dry_run else 'Building'} point light candidates "
        f"({len(candidates)} g_LightParam shaders) with {args.jobs} workers...")
  with concurrent.futures.ProcessPoolExecutor(max_workers=args.jobs) as ex:
    for done, (hash_str, matched, blob, err, samples_ao) in enumerate(ex.map(ProcessOne, work, chunksize=8), 1):
      if err is not None:
        errors.append(f"{hash_str}: {err}")
      elif matched:
        results.append((int(hash_str, 16), PAK_FLAG_SAMPLES_AO if samples_ao else 0, blob))
        if samples_ao:
          ao_hashes.append(int(hash_str, 16))
      if done % 500 == 0 or done == len(candidates):
        print(f"  [{done}/{len(candidates)}] lights={len(results)} errors={len(errors)} ({time.perf_counter() - t0:.1f}s)",
              flush=True)

  if errors:
    print(f"aborted: {len(errors)} shader(s) failed:", file=sys.stderr)
    for line in errors[:20]:
      print("  " + line, file=sys.stderr)
    return 1

  if not results:
    print("aborted: no point light shaders matched", file=sys.stderr)
    return 1

  if existing_hashes is not None:
    new_hashes = {crc for crc, _, _ in results}
    removed = sorted(existing_hashes - new_hashes)
    if removed and not args.allow_removals:
      print(f"aborted: {len(removed)} hash(es) from existing {args.output_pak.name} are missing in this dump "
            f"(pass --allow-removals to accept a new full baseline):", file=sys.stderr)
      for h in removed[:20]:
        print(f"  0x{h:08X}", file=sys.stderr)
      return 1

  # Compared as text, so a damaged list counts as different too.
  ao_list = RenderAoList(sorted(ao_hashes))
  old_ao_list = AO_LIST.read_text(encoding="utf-8") if AO_LIST.exists() else ""
  ao_changed = ao_list != old_ao_list
  if ao_changed:
    old_hashes = {int(h, 16) for h in re.findall(r"^0x[0-9A-Fa-f]{8}$", old_ao_list, re.M)}
    added = sorted(set(ao_hashes) - old_hashes)
    gone = sorted(old_hashes - set(ao_hashes))
    print(f"{AO_LIST.name} differs from this dump: {len(added)} new, {len(gone)} gone AO-reading light(s)",
          file=sys.stderr)
    for sign, changed in (("+", added), ("-", gone)):
      for h in changed[:20]:
        print(f"  {sign} 0x{h:08X}", file=sys.stderr)
    if not args.update_ao_list:
      print("aborted before writing (pass --update-ao-list to accept the list of this dump)", file=sys.stderr)
      return 1

  if args.dry_run:
    print(f"dry-run OK: {len(results)} point light shaders ({len(ao_hashes)} read the AO) wrapped cleanly "
          f"in {time.perf_counter() - t0:.1f}s")
    return 0

  print("Compressing with Windows LZMS...", flush=True)
  uncomp_bytes, total_bytes = shader_pack.WritePak(
      args.output_pak, results, shader_pack.PAK_TYPE_POINT_LIGHTS, PAK_KNOWN_FLAGS, versions)
  print(f"Wrote {args.output_pak} v{versions[0]}.{versions[1]}: {len(results)} shaders ({len(ao_hashes)} read the AO), "
        f"{uncomp_bytes / 1e6:.2f} MB -> {total_bytes / 1e6:.2f} MB "
        f"({100.0 * (total_bytes - shader_pack.PAK_HEADER_BYTES) / uncomp_bytes:.1f}%) in {time.perf_counter() - t0:.1f}s")
  if ao_changed:
    AO_LIST.write_text(ao_list, encoding="utf-8")
    print(f"Wrote {AO_LIST.name}: {len(ao_hashes)} hashes.")
  return 0


if __name__ == "__main__":
  sys.exit(main())
