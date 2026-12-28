#!/usr/bin/env python3
"""Builds the external compressed material shader pack (renodx/ffxiv-materials.pak).

Disassembles every CRC32-verified character/object material pixel shader reading both g_AmbientParam
and g_SamplerOcclusion (excluding Composite_0x3ED01E99) in memory via d3dcompiler_47.dll, translates
it with bit-exact DXBC literals via asm_to_hlsl.py, patches it for:
  - Full-res bent normals (t24) steering diffuse L1 SH probes and bending rough cubemap IBL
  - Cone-based specular occlusion (CosineCapOverlap) on cubemap IBL
  - Jimenez et al. (2016) multi-bounce diffuse AO (on shaders with colored diffuse AO)
  - Reactive pupils (CUSTOM_PUPIL_SCALE) preserved on the ~32 overlapping iris shaders
compiles all variants in parallel with fxc.exe, and packs the DXBC bytecodes into a single
Windows-LZMS compressed RXMP v4 archive read at startup by material_pack.hpp / shader_pack.hpp.

Usage:
  python build_material_pack.py <cso or asm folder> <output pak> [--dry-run] [--fxc <path>] [--cache <dir>] [--jobs <N>] [--allow-removals]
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
import generate_from_asm
import shader_pack

PAK_FLAG_IRIS = 1
PAK_FLAG_MULTIBOUNCE = 2
PAK_KNOWN_FLAGS = PAK_FLAG_IRIS | PAK_FLAG_MULTIBOUNCE

PAT_SH = re.compile(
    r"(?P<indent>  )(?P<out>r\d+)\.x = saturate\(dot\((?P<vec>r\d+)\.xyzw, g_AmbientParam\.param\.sh\.param\[0\]\.xyzw\)\);\n"
    r"  (?P=out)\.y = saturate\(dot\((?P=vec)\.xyzw, g_AmbientParam\.param\.sh\.param\[1\]\.xyzw\)\);\n"
    r"  (?P=out)\.z = saturate\(dot\((?P=vec)\.xyzw, g_AmbientParam\.param\.sh\.param\[2\]\.xyzw\)\);")

PAT_SKY_SH = re.compile(
    r"(?P<indent>  )(?P<out>r\d+)\.x = saturate\(dot\((?P<vec>r\d+)\.xyzw, g_AmbientParam\.skySh\.param\[0\]\.xyzw\)\);\n"
    r"  (?P=out)\.y = saturate\(dot\((?P=vec)\.xyzw, g_AmbientParam\.skySh\.param\[1\]\.xyzw\)\);\n"
    r"  (?P=out)\.z = saturate\(dot\((?P=vec)\.xyzw, g_AmbientParam\.skySh\.param\[2\]\.xyzw\)\);")

PAT_INV_VIEW_R = re.compile(
    r"  (?P<w>r\d+)\.x = dot\(g_CameraParameter\.m_InverseViewMatrix\._m00_m01_m02, (?P<r>r\d+)\.xyz\);\n"
    r"  (?P=w)\.y = dot\(g_CameraParameter\.m_InverseViewMatrix\._m10_m11_m12, (?P=r)\.xyz\);\n"
    r"  (?P=w)\.z = dot\(g_CameraParameter\.m_InverseViewMatrix\._m20_m21_m22, (?P=r)\.xyz\);")

PAT_CUBE_SAMPLE = re.compile(
    r"g_SamplerReflectionArray_T\.SampleLevel\(g_SamplerReflectionArray_S_s, (?P<coord>r\d+)\.xyzw, (?P<mip>r\d+\.[xyzw])\)\.xyzw;")

PAT_AO_COLORED = re.compile(
    r"  (?P<tmp>r\d+\.[xyzw]{3}) = min\((?P<alb>r\d+\.[xyzw]{3}), \(float3\)\(0\.699999988\)\);\n"
    r"  (?P=tmp) = -(?P=tmp) \+ \(float3\)\(1\.0\);\n"
    r"  (?P=tmp) = min\((?P=tmp), \(float3\)\(1\.0\)\);\n"
    r"  (?P<logao>r\d+\.[xyzw]) = log2\((?P<ao>r\d+\.[xyzw])\);\n"
    r"  (?P=tmp) = (?:(?P<logao3>r\d+\.[xyzw]{3}) \* (?P=tmp)|(?P=tmp) \* (?P<logao3b>r\d+\.[xyzw]{3}));\n"
    r"  (?P=tmp) = exp2\((?P=tmp)\);")

PAT_AO_SQUARE = re.compile(
    r"  (?P<ao>r\d+\.[xyzw]) = (?P=ao) \* (?P=ao) \+ -1\.0;\n"
    r"(?:[^\n]*\n){0,4}"
    r"  (?P<ao_out>r\d+\.[xyzw]) = saturate\([^;\n]*\b(?P=ao)\b[^;\n]*\);")


def PatchMaterialHlsl(hlsl: str, asm_text: str) -> tuple[str, bool, bool]:
  """Patches translated material HLSL. Returns (patched_hlsl, is_iris, has_multibounce)."""
  is_iris = generate_from_asm.IsIris(asm_text)
  if is_iris:
    hlsl, iris_cnt = generate_from_asm.PatchIris(hlsl, asm_text)
    if iris_cnt != 1:
      raise ValueError(f"iris patch matched {iris_cnt} sites")

  sh_matches = list(PAT_SH.finditer(hlsl))
  if len(sh_matches) != 2:
    raise ValueError(f"expected 2 SH blocks, found {len(sh_matches)}")
  sh_diff, sh_refl = sh_matches[0], sh_matches[1]
  n_reg = sh_diff.group("vec")
  r_reg = sh_refl.group("vec")

  inv_matches = [m for m in PAT_INV_VIEW_R.finditer(hlsl) if m.group("r") == r_reg]
  if len(inv_matches) != 1:
    raise ValueError(f"expected 1 InverseViewMatrix transform for {r_reg}, found {len(inv_matches)}")
  inv_m = inv_matches[0]

  # Capture every g_SamplerReflectionArray_T.SampleLevel(...) regardless of argument shape so an
  # unexpected swizzle or operand form can never silently slip past validation.
  cube_matches = []
  for call_m in re.finditer(r"g_SamplerReflectionArray_T\.SampleLevel\(", hlsl):
    cm = PAT_CUBE_SAMPLE.match(hlsl, call_m.start())
    if cm is None:
      line_start = hlsl.rfind("\n", 0, call_m.start()) + 1
      line_end = hlsl.find("\n", call_m.start())
      bad_line = hlsl[line_start : (len(hlsl) if line_end == -1 else line_end)].strip()
      raise ValueError(f"unexpected cubemap sample syntax: {bad_line}")
    cube_matches.append(cm)
  if not cube_matches:
    raise ValueError("no g_SamplerReflectionArray_T.SampleLevel found")
  mip_expr = cube_matches[0].group("mip")
  inv_w = inv_m.group("w")

  def LastComponentWrite(region: str, reg: str, comp: str) -> re.Match[str] | None:
    writes = list(re.finditer(
        rf"^\s*({re.escape(reg)}\.[xyzw]*{comp}[xyzw]*)\s*=\s*([^;\n]+);$",
        region,
        re.MULTILINE,
    ))
    return writes[-1] if writes else None

  # Verify every cubemap sample uses the same mip and its coordinate register traces directly from
  # inv_w.xyz (either directly or through an unbroken dot -> rsqrt -> mul normalization chain).
  for cm in cube_matches:
    if cm.group("mip") != mip_expr:
      raise ValueError(f"cubemap mip mismatch: {mip_expr} vs {cm.group('mip')}")
    coord = cm.group("coord")
    if cm.start() <= inv_m.end():
      raise ValueError("cubemap sample before InverseViewMatrix transform")
    between_inv_cube = hlsl[inv_m.end():cm.start()]
    inv_writes = list(re.finditer(
        rf"^\s*({re.escape(inv_w)}\.[xyzw]*[xyz][xyzw]*)\s*=\s*([^;\n]+);$",
        between_inv_cube,
        re.MULTILINE,
    ))
    coord_writes = inv_writes if coord == inv_w else list(re.finditer(
        rf"^\s*({re.escape(coord)}\.[xyzw]*[xyz][xyzw]*)\s*=\s*([^;\n]+);$",
        between_inv_cube,
        re.MULTILINE,
    ))
    if coord == inv_w and not coord_writes:
      continue
    if not coord_writes:
      raise ValueError(f"cubemap coord {coord}.xyz is not derived from InverseViewMatrix output {inv_w}.xyz")
    if coord == inv_w and len(coord_writes) != 1:
      raise ValueError(f"InverseViewMatrix output {inv_w}.xyz written {len(coord_writes)} times before cubemap sample")
    last_w = coord_writes[-1]
    if coord != inv_w and any(w.start() < last_w.start() for w in inv_writes):
      raise ValueError(f"InverseViewMatrix output {inv_w}.xyz overwritten before normalizing into {coord}.xyz")
    norm_rhs = re.fullmatch(
        rf"(?:(?P<s1>r\d+\.[xyzw]{{3}})\s*\*\s*{re.escape(inv_w)}\.xyz|{re.escape(inv_w)}\.xyz\s*\*\s*(?P<s2>r\d+\.[xyzw]{{3}}))",
        last_w.group(2).strip(),
    )
    if last_w.group(1) != f"{coord}.xyz" or not norm_rhs:
      raise ValueError(f"cubemap coord {coord} assignment '{last_w.group(0).strip()}' does not normalize {inv_w}.xyz")
    rsq_splat = norm_rhs.group("s1") or norm_rhs.group("s2")
    rsq_reg, rsq_comp3 = rsq_splat.split(".")
    if rsq_comp3 != rsq_comp3[0] * 3:
      raise ValueError(f"unexpected non-scalar rsqrt splat {rsq_splat}")
    rsq_comp = rsq_comp3[0]
    rsq_scalar = f"{rsq_reg}.{rsq_comp}"
    before_norm = between_inv_cube[:last_w.start()]
    rsq_w = LastComponentWrite(before_norm, rsq_reg, rsq_comp)
    if rsq_w is None or rsq_w.group(1) != rsq_scalar:
      raise ValueError(f"missing rsqrt write for {rsq_scalar} before normalizing {inv_w}.xyz")
    rsq_rhs = re.fullmatch(r"rsqrt\((r\d+\.[xyzw])\)", rsq_w.group(2).strip())
    if rsq_rhs is None:
      raise ValueError(f"last write to {rsq_scalar} is '{rsq_w.group(0).strip()}', expected rsqrt(...)")
    dot_scalar = rsq_rhs.group(1)
    dot_reg, dot_comp = dot_scalar.split(".")
    dot_w = LastComponentWrite(before_norm[:rsq_w.start()], dot_reg, dot_comp)
    if (dot_w is None or dot_w.group(1) != dot_scalar
        or dot_w.group(2).strip() != f"dot({inv_w}.xyz, {inv_w}.xyz)"):
      raise ValueError(f"last write to {dot_scalar} before rsqrt is not dot({inv_w}.xyz, {inv_w}.xyz)")

  first_r_pos = min(inv_m.start(), sh_refl.start())
  mip_pat = re.compile(rf"  {re.escape(mip_expr)} = {re.escape(mip_expr)} \* 6\.0;")
  if mip_pat.search(hlsl, 0, first_r_pos) is None:
    raise ValueError(f"mip {mip_expr} not computed before first reflection use")

  # Verify N is already valid at first_pos if reflection comes before diffuse SH
  first_pos = min(first_r_pos, sh_diff.start())
  if first_pos < sh_diff.start():
    between = hlsl[first_pos:sh_diff.start()]
    if re.search(rf"  {re.escape(n_reg)}\.[xyzw]*[xyz][xyzw]* =", between):
      raise ValueError(f"{n_reg}.xyz overwritten between reflection and diffuse SH")

  # Locate AO block (standard colored diffuse AO or fallback without colored diffuse AO)
  ao_matches = list(PAT_AO_COLORED.finditer(hlsl))
  has_multibounce = False
  if len(ao_matches) == 1:
    ao_m = ao_matches[0]
    ao_scalar = ao_m.group("ao")
    ao_albedo = ao_m.group("alb")
    ao_tmp = ao_m.group("tmp")
    logao = ao_m.group("logao")
    logao3 = ao_m.group("logao3") or ao_m.group("logao3b")
    log_reg, log_comp = logao.split(".")
    if logao3 != f"{log_reg}.{log_comp * 3}":
      raise ValueError(f"colored AO log2 splat mismatch: {logao} vs {logao3}")
    ao_insert_pos = ao_m.end()
    scan_start = ao_m.end()
    has_multibounce = True
  elif len(ao_matches) == 0:
    occ_m = re.search(r"  r\d+\.[xyzw] = g_SamplerOcclusion_T\.Sample\(g_SamplerOcclusion_S_s, r\d+\.[xyzw]{2}\)\.x;", hlsl)
    if not occ_m:
      raise ValueError("no g_SamplerOcclusion_T.Sample found")
    sq_matches = list(PAT_AO_SQUARE.finditer(hlsl, occ_m.end()))
    if len(sq_matches) != 1:
      raise ValueError(f"toon AO square pattern matched {len(sq_matches)} times")
    ao_scalar = sq_matches[0].group("ao_out")
    ao_insert_pos = None
    scan_start = sq_matches[0].end()
  else:
    raise ValueError(f"unexpected {len(ao_matches)} colored AO blocks")

  ao_reg, ao_comp = ao_scalar.split(".")
  ao_splat = f"{ao_reg}.{ao_comp * 3}"

  # Locate the unique specular IBL * ao_splat line before ao_scalar is overwritten
  write_pat = re.compile(rf"^\s*{re.escape(ao_reg)}\.[xyzw]*{ao_comp}[xyzw]*\s*=")
  splat_pat = re.compile(rf"\b{re.escape(ao_splat)}\b")
  spec_match_span = None
  pos = scan_start
  for line in hlsl[scan_start:].splitlines(keepends=True):
    if splat_pat.search(line):
      if spec_match_span is not None:
        raise ValueError(f"multiple specular uses of {ao_splat} before overwrite")
      spec_match_span = (pos, pos + len(line), line)
    if write_pat.match(line):
      break
    pos += len(line)
  if spec_match_span is None:
    raise ValueError(f"no specular use of {ao_splat} before overwrite")

  edits: list[tuple[int, int, str]] = []

  bent_init = (
      f"  const float3 _mod_geom_normal = normalize({n_reg}.xyz);\n"
      "  float3 _mod_bent_normal;\n"
      "  float _mod_bent_openness;\n"
      "  const bool _mod_has_bent = LoadBentNormal(g_ModBentNormalT, v0.xy, _mod_geom_normal, _mod_bent_normal, _mod_bent_openness);\n"
  )
  refl_bend = (
      f"  const float3 _mod_refl_dir = normalize({r_reg}.xyz);\n"
      f"  const float _mod_roughness = 1.f - sqrt(saturate(1.f - {mip_expr} * (1.f / 6.f)));\n"
      f"  const float4 _mod_bent_r = float4(BendRoughReflection({r_reg}.xyz, _mod_refl_dir, _mod_bent_normal, _mod_roughness, _mod_has_bent), 1.f);\n"
  )

  if first_pos == first_r_pos:
    edits.append((first_r_pos, first_r_pos, bent_init + refl_bend))
  else:
    edits.append((first_pos, first_pos, bent_init))
    edits.append((first_r_pos, first_r_pos, refl_bend))

  sh_out = sh_diff.group("out")
  edits.append((
      sh_diff.start(),
      sh_diff.end(),
      "  const float4 _mod_diffuse_sh_n = MixBentShNormal(_mod_geom_normal, _mod_bent_normal, _mod_has_bent);\n"
      f"  {sh_out}.x = saturate(dot(_mod_diffuse_sh_n, g_AmbientParam.param.sh.param[0].xyzw));\n"
      f"  {sh_out}.y = saturate(dot(_mod_diffuse_sh_n, g_AmbientParam.param.sh.param[1].xyzw));\n"
      f"  {sh_out}.z = saturate(dot(_mod_diffuse_sh_n, g_AmbientParam.param.sh.param[2].xyzw));",
  ))

  refl_out = sh_refl.group("out")
  edits.append((
      sh_refl.start(),
      sh_refl.end(),
      f"  {refl_out}.x = saturate(dot(_mod_bent_r, g_AmbientParam.param.sh.param[0].xyzw));\n"
      f"  {refl_out}.y = saturate(dot(_mod_bent_r, g_AmbientParam.param.sh.param[1].xyzw));\n"
      f"  {refl_out}.z = saturate(dot(_mod_bent_r, g_AmbientParam.param.sh.param[2].xyzw));",
  ))
  r_write_m = re.search(rf"^\s*{re.escape(r_reg)}\.[xyzw]*[xyz][xyzw]*\s*=", hlsl[first_r_pos:], re.MULTILINE)
  sky_scan_end = first_r_pos + r_write_m.start() if r_write_m else len(hlsl)
  sky_replaced = 0
  for sky_m in PAT_SKY_SH.finditer(hlsl, first_r_pos, sky_scan_end):
    if sky_m.group("vec") == r_reg:
      sky_out = sky_m.group("out")
      edits.append((
          sky_m.start(),
          sky_m.end(),
          f"  {sky_out}.x = saturate(dot(_mod_bent_r, g_AmbientParam.skySh.param[0].xyzw));\n"
          f"  {sky_out}.y = saturate(dot(_mod_bent_r, g_AmbientParam.skySh.param[1].xyzw));\n"
          f"  {sky_out}.z = saturate(dot(_mod_bent_r, g_AmbientParam.skySh.param[2].xyzw));",
      ))
      sky_replaced += 1
  if "g_AmbientParam.skySh.param" in hlsl and sky_replaced != 1:
    raise ValueError(f"expected 1 skySh block using {r_reg}, replaced {sky_replaced}")
  edits.append((
      inv_m.start(),
      inv_m.end(),
      f"  {inv_w}.x = dot(g_CameraParameter.m_InverseViewMatrix._m00_m01_m02, _mod_bent_r.xyz);\n"
      f"  {inv_w}.y = dot(g_CameraParameter.m_InverseViewMatrix._m10_m11_m12, _mod_bent_r.xyz);\n"
      f"  {inv_w}.z = dot(g_CameraParameter.m_InverseViewMatrix._m20_m21_m22, _mod_bent_r.xyz);",
  ))

  if has_multibounce and ao_insert_pos is not None:
    edits.append((
        ao_insert_pos,
        ao_insert_pos,
        f"\n  {ao_tmp} = ComputeMaterialDiffuseAo({ao_tmp}, {ao_scalar}, {ao_albedo});",
    ))

  spec_start, spec_end, spec_line = spec_match_span
  patched_spec_line = splat_pat.sub("_mod_spec_occ.xxx", spec_line, count=1)
  edits.append((
      spec_start,
      spec_end,
      f"  const float _mod_spec_occ = ComputeBentSpecularOcclusion({ao_scalar}, _mod_geom_normal, _mod_refl_dir, "
      "_mod_bent_normal, _mod_bent_openness, _mod_roughness, _mod_has_bent);\n"
      + patched_spec_line,
  ))

  ordered = sorted(edits, key=lambda e: (e[0], e[1]))
  prev_end = -1
  for start, end, _ in ordered:
    if start < prev_end:
      raise ValueError(f"overlapping patch edits at {start} < {prev_end}")
    prev_end = max(prev_end, end)
  for start, end, repl in reversed(ordered):
    hlsl = hlsl[:start] + repl + hlsl[end:]

  preamble = (
      '#include "ao_bent_common.hlsli"\n'
      "Texture2D<float4> g_ModBentNormalT : register(t24);\n\n"
  )
  return preamble + hlsl, is_iris, has_multibounce


def ProcessOne(args: tuple[str, str, str | None, str | None, str, bool]) -> tuple[str, int, bytes | None, str | None]:
  hash_str, cso_path_str, fxc_path, cache_dir_str, include_hash, dry_run = args
  cso_path_in = pathlib.Path(cso_path_str)
  if not cso_path_in.exists():
    return (hash_str, 0, None, f"missing DXBC binary {cso_path_in}")
  cso_bytes = cso_path_in.read_bytes()
  expected_crc = int(hash_str, 16)
  actual_crc = zlib.crc32(cso_bytes) & 0xFFFFFFFF
  if actual_crc != expected_crc:
    return (hash_str, 0, None, f"CSO CRC32 mismatch: file={hash_str} actual=0x{actual_crc:08X}")
  try:
    asm_text = shader_pack.DisassembleDxbc(cso_bytes)
    hlsl = asm_to_hlsl.TranslateText(asm_text, cso_path_in.name, cso_bytes=cso_bytes)
    patched, is_iris, has_multibounce = PatchMaterialHlsl(hlsl, asm_text)
  except Exception as e:
    return (hash_str, 0, None, f"patch: {e}")

  flags = (PAK_FLAG_IRIS if is_iris else 0) | (PAK_FLAG_MULTIBOUNCE if has_multibounce else 0)
  if dry_run:
    return (hash_str, flags, b"", None)

  blob, err = shader_pack.CompileCachedPs50(
      fxc_path, pathlib.Path(cache_dir_str), GAME_DIR, hash_str, include_hash, patched)
  return (hash_str, flags, blob, err)


def main() -> int:
  parser = argparse.ArgumentParser(description=__doc__)
  parser.add_argument("source_dir", type=pathlib.Path, help="Dump cso/ or asm/ folder")
  parser.add_argument("output_pak", type=pathlib.Path, help="Output .pak path (e.g. renodx/ffxiv-materials.pak)")
  parser.add_argument("--dry-run", action="store_true", help="Translate and patch all shaders without running fxc")
  parser.add_argument("--fxc", type=str, default=None, help="Path to fxc.exe")
  parser.add_argument("--cache", type=pathlib.Path, default=None, help="Cache directory for compiled .cso files")
  parser.add_argument("--jobs", type=int, default=os.cpu_count() or 8, help="Parallel worker processes")
  parser.add_argument("--allow-removals", action="store_true",
                      help="Allow replacing an existing .pak even when hashes from the previous pack are missing")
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
        if (row.get("type") == "ps" and "g_AmbientParam" in row.get("cbuffers", "")
            and "g_SamplerOcclusion" in row.get("textures", "")):
          hash_str = row["hash"].upper().replace("0X", "0x")
          if hash_str == "0x3ED01E99":
            continue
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
      if hash_str == "0x3ED01E99":
        continue
      raw = cso_path.read_bytes()
      if b"g_AmbientParam" not in raw or b"g_SamplerOcclusion" not in raw:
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
    print("error: no material shaders found in cso folder", file=sys.stderr)
    return 1

  try:
    existing_hashes = shader_pack.ReadExistingPakHashes(
        args.output_pak, shader_pack.PAK_TYPE_MATERIALS, PAK_KNOWN_FLAGS, accepted_versions=(1, 2, 3, 4))
  except ValueError as e:
    if not args.allow_removals:
      print(f"aborted: existing baseline {args.output_pak} is invalid ({e}); "
            f"pass --allow-removals to rebuild from scratch", file=sys.stderr)
      return 1
    existing_hashes = None
  if existing_hashes is not None:
    new_hashes = {int(h, 16) for h, _ in candidates}
    removed = sorted(existing_hashes - new_hashes)
    if removed and not args.allow_removals:
      print(f"aborted: {len(removed)} hash(es) from existing {args.output_pak.name} are missing in this dump "
            f"(pass --allow-removals to accept a new full baseline):", file=sys.stderr)
      for h in removed[:20]:
        print(f"  0x{h:08X}", file=sys.stderr)
      return 1

  include_hash = shader_pack.HashDependencies(
      [GAME_DIR / "ao_bent_common.hlsli", GAME_DIR / "shared.h"], GAME_DIR, fxc_path)
  cache_dir = args.cache or (GAME_DIR / ".material_pack_cache")
  if not args.dry_run:
    cache_dir.mkdir(parents=True, exist_ok=True)

  work = [(h, p, fxc_path, str(cache_dir), include_hash, args.dry_run) for h, p in candidates]
  results: list[tuple[int, int, bytes]] = []
  errors: list[str] = []
  iris_count = 0

  print(f"{'Dry-running' if args.dry_run else 'Building'} {len(candidates)} material shaders with {args.jobs} workers...")
  with concurrent.futures.ProcessPoolExecutor(max_workers=args.jobs) as ex:
    for done, (hash_str, flags, blob, err) in enumerate(ex.map(ProcessOne, work, chunksize=8), 1):
      if err is not None:
        errors.append(f"{hash_str}: {err}")
      else:
        results.append((int(hash_str, 16), flags, blob))
        if flags & PAK_FLAG_IRIS:
          iris_count += 1
      if done % 500 == 0 or done == len(candidates):
        print(f"  [{done}/{len(candidates)}] ok={len(results)} errors={len(errors)} ({time.perf_counter() - t0:.1f}s)",
              flush=True)

  if errors:
    print(f"aborted: {len(errors)} shader(s) failed:", file=sys.stderr)
    for line in errors[:20]:
      print("  " + line, file=sys.stderr)
    return 1

  if args.dry_run:
    print(f"dry-run OK: {len(results)} material shaders patched cleanly ({iris_count} with iris patch) "
          f"in {time.perf_counter() - t0:.1f}s")
    return 0

  print("Compressing with Windows LZMS...", flush=True)
  uncomp_bytes, total_bytes = shader_pack.WritePak(
      args.output_pak, results, shader_pack.PAK_TYPE_MATERIALS, PAK_KNOWN_FLAGS, versions)
  print(f"Wrote {args.output_pak} v{versions[0]}.{versions[1]}: {len(results)} shaders ({iris_count} iris), "
        f"{uncomp_bytes / 1e6:.2f} MB -> {total_bytes / 1e6:.2f} MB "
        f"({100.0 * (total_bytes - shader_pack.PAK_HEADER_BYTES) / uncomp_bytes:.1f}%) in {time.perf_counter() - t0:.1f}s")
  return 0


if __name__ == "__main__":
  sys.exit(main())
