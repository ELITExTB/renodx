#!/usr/bin/env python3
"""Builds the external compressed parallax shader pack (renodx/ffxiv-parallax.pak).

The game's background materials with parallax occlusion mapping share one block per texture layer
(1632 pixel shaders in the Dec 2026 dump, one or two layers). Translates them from the dump's bytecode
(asm_to_hlsl.py), puts TraceParallax (materials/parallax.hlsli) in place of every block and writes the
sun shadow inside the relief and its height next to the sky visibility in o3.z (materials/parallax_shadow.hlsli).

Usage:
  python build_parallax_pack.py <cso or asm folder> <output pak> [--dry-run] [--fxc <path>] [--cache <dir>] [--jobs <N>] [--allow-removals]
"""

import argparse
import concurrent.futures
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
import shader_pack

R2 = r"r\d+\.[xyzw]{2}"
R1 = r"r\d+\.[xyzw]"
V3 = r"-?r\d+\.[xyzw]{3}"

PAT_LOOP = re.compile(r"^( *)\[loop\] while \(true\) \{$", re.M)
PAT_CONDITION = re.compile(rf"\[branch\] if \(asuint\(({R1})\) != 0u\) \{{")
PAT_HEIGHT = re.compile(
    rf"= (?P<map>g_SamplerNormalMap[01]_T)\.SampleGrad\((?P<sampler>g_SamplerNormalMap[01]_S_s), {R2}, (?P<ddx>{R2}), (?P<ddy>{R2})\)\.z;")
PAT_START = re.compile(rf"  (?P<uv>{R2}) = {R2} \* \(float2\)\(0\.5\) \+ (?P=uv);")
PAT_AXES = re.compile(
    rf"  (?P<v>r\d+)\.x = dot\((?P<x>{V3}), (?P<view>-v\d+\.xyz)\);\n"
    rf" *(?P=v)\.y = dot\((?P<y>{V3}), (?P=view)\);\n"
    rf" *(?P=v)\.z = dot\((?P<n>{V3}), (?P=view)\);")
PAT_SKY = re.compile(rf"  o3\.z = ({R1});")


def BlockEnd(hlsl: str, start: int) -> int:
  """Position behind the brace that closes the first one from start on, its else branch included."""
  depth = 0
  for match in re.finditer(r"[{}]", hlsl[start:]):
    depth += 1 if match.group() == "{" else -1
    if depth == 0:
      end = start + match.end()
      if hlsl.startswith(" else {", end):
        return BlockEnd(hlsl, end)
      return end
  raise ValueError("unbalanced braces")


def One(pattern: re.Pattern, text: str, what: str) -> re.Match:
  matches = list(pattern.finditer(text))
  if len(matches) != 1:
    raise ValueError(f"expected one {what}, found {len(matches)}")
  return matches[0]


def Writes(text: str, operand: str) -> bool:
  """Whether text assigns any component of the register operand (like -r5.yzw)."""
  register, components = operand.lstrip("-").split(".")
  return any(set(m.group(1)) & set(components)
             for m in re.finditer(rf"^ *{register}\.([xyzw]+) = ", text, re.M))


def PatchParallaxHlsl(hlsl: str) -> str:
  """Replaces the parallax block of each layer and the sky visibility output."""
  if "row_major float3x4 m_ViewMatrix;" not in hlsl or "} g_CameraParameter" not in hlsl:
    raise ValueError("no g_CameraParameter.m_ViewMatrix")
  loops = list(PAT_LOOP.finditer(hlsl))
  if len(loops) not in (1, 2):
    raise ValueError(f"expected 1 or 2 loops, found {len(loops)}")

  edits: list[tuple[int, int, str]] = []
  first_weight = shadow_weight = None
  for index, loop in enumerate(loops):
    # The block: [branch] if (N.V * scale * weight > 0) { mip; [branch] if (mip < 3.5) { march } }
    openings = [m for m in PAT_CONDITION.finditer(hlsl, 0, loop.start())
                if BlockEnd(hlsl, m.start()) > loop.end()]
    if len(openings) != 2:
      raise ValueError(f"loop {index}: expected 2 enclosing branches, found {len(openings)}")
    start = openings[0].start()
    end = BlockEnd(hlsl, start)
    block = hlsl[start:end]
    before = hlsl[:start]

    condition = openings[0].group(1)
    test = list(re.finditer(rf"^  {re.escape(condition)} = asfloat\(-\(int\)\(0\.0 < ({R1})\)\);$", before, re.M))
    if not test:
      raise ValueError(f"loop {index}: condition not found")
    product = test[-1].group(1)
    factors = re.search(
        rf"^  (?P<p>{R1}) = (?P<ndv>{R1}) \* (?P<scale>g_MaterialParameter\[1[45]\]\.w);\n"
        rf"(?:  {re.escape(product)} = (?P<weight>{R1}) \* (?P=p);\n)?\Z", before[:test[-1].start()], re.M)
    if factors is None or (factors["weight"] is None and factors["p"] != product):
      raise ValueError(f"loop {index}: N.V * scale (* weight) not found")
    if (factors["weight"] is None) != (len(loops) == 1):
      raise ValueError(f"loop {index}: layer weight doesn't fit {len(loops)} layer(s)")

    height = One(PAT_HEIGHT, block, "height sample")
    march_start = One(PAT_START, block, "march start")
    uv = march_start["uv"]
    axes = One(PAT_AXES, block, "view vector")
    if not all(token in block for token in (f"{factors['scale']} * 66.6666641", "* 42.0 + 8.0", "* 70.0)")):
      raise ValueError(f"loop {index}: not the known march")
    if block.count("SampleLevel(") != 5:
      raise ValueError(f"loop {index}: expected 5 cavity samples")

    # What the block hands on: both else branches set the uv offset and the cavity to 0.
    branches = block.split("} else {")[1:]
    outputs = [{f"{register}.{component}" for register, components in
                re.findall(r"^ *(r\d+)\.([xyzw]+) = (?:\(float[23]\)\()?asfloat\(0x00000000\)\)?;$", branch, re.M)
                for component in components} for branch in branches]
    uv_register, uv_components = uv.split(".")
    cavity = (outputs[0] if outputs else set()) - {f"{uv_register}.{component}" for component in uv_components}
    if len(outputs) != 2 or outputs[0] != outputs[1] or len(outputs[0]) != 3 or len(cavity) != 1:
      raise ValueError(f"loop {index}: unexpected outputs {outputs}")

    # Every input must still hold its value where the block starts: not written before its use in it.
    slant = One(re.compile(rf"= saturate\({re.escape(factors['ndv'])}\);"), block[:axes.start()], "saturated N.V")
    for operand, used in ((height["ddx"], height.start()), (height["ddy"], height.start()),
                          (axes["x"], axes.start()), (axes["y"], axes.start()), (axes["n"], axes.start()),
                          (uv, march_start.start()), (factors["ndv"], slant.start())):
      if Writes(block[:used], operand):
        raise ValueError(f"loop {index}: {operand} is overwritten before its use")
    if (height["map"], height["sampler"], factors["scale"]) != (
        f"g_SamplerNormalMap{index}_T", f"g_SamplerNormalMap{index}_S_s", f"g_MaterialParameter[{14 + index}].w"):
      raise ValueError(f"loop {index}: height map, sampler and depth don't belong to the same layer")
    if edits and start < edits[-1][1]:
      raise ValueError(f"loop {index}: overlaps the layer before")
    weight = factors["weight"] or "1.f"
    after_test = before[test[-1].end():]
    for operand in (factors["ndv"], *((factors["weight"],) if factors["weight"] else ())):
      if Writes(after_test, operand) or Writes(before[factors.start("p"):test[-1].end()], operand):
        raise ValueError(f"loop {index}: {operand} changes before the block")

    name = f"_mod_layer{index}"
    if len(loops) == 2 and index == 1:
      shadow_weight = weight
      # Both layers' step counts use the first weight, the second one is only its source.
      complement = list(re.finditer(rf"^ *{re.escape(first_weight)} = -{re.escape(weight)} \+ 1\.0;$",
                                    hlsl[:edits[0][0]], re.M))
      if not complement:
        raise ValueError(f"the layer weights {first_weight} and {weight} aren't complementary")
      One(re.compile(rf" = -{re.escape(first_weight)} \+ 1\.0;"), hlsl[edits[0][0]:edits[0][1]], "first layer's weight")
      first_register, first_component = first_weight.split(".")
      squared = One(re.compile(rf"^ *({first_register}\.\w*{first_component}\w*) = -\1 \* \1 \+ \(float2\)\(1\.0\);$", re.M),
                    block[:axes.start()], "second layer's weight")
      if (Writes(hlsl[complement[-1].end():start], first_weight) or Writes(hlsl[complement[-1].end():start], weight)
          or Writes(block[:squared.start()], first_weight)):
        raise ValueError(f"the layer weights {first_weight} and {weight} change before their use")
    first_weight = weight
    edits.append((start, end,
                  f"const ParallaxHit {name} = TraceParallax(\n"
                  f"      {height['map']}, {height['sampler']}, {uv}, {height['ddx']}, {height['ddy']},\n"
                  f"      float3(dot({axes['x']}, {axes['view']}), dot({axes['y']}, {axes['view']}), dot({axes['n']}, {axes['view']})),\n"
                  f"      float3(dot({axes['x']}, _mod_sun), dot({axes['y']}, _mod_sun), dot({axes['n']}, _mod_sun)),\n"
                  f"      {factors['ndv']}, {factors['scale']}, {weight});\n"
                  + (f"  const float _mod_shadow = lerp(_mod_layer0.shadow, _mod_layer1.shadow, {weight});\n"
                     f"  const float _mod_height = lerp(_mod_layer0.height, _mod_layer1.height, {weight});\n"
                     if shadow_weight is not None else "")
                  + f"  {uv} = {name}.offset;\n"
                  f"  {cavity.pop()} = {name}.cavity;"))
  if len(loops) == 1:
    start, end, text = edits[0]
    edits[0] = (start, end, text + "\n  const float _mod_shadow = _mod_layer0.shadow;"
                                 "\n  const float _mod_height = _mod_layer0.height;")

  sky = One(PAT_SKY, hlsl, "sky visibility output")
  edits.append((sky.start(), sky.end(), f"  o3.z = EncodeParallax({sky.group(1)}, _mod_shadow, _mod_height);"))

  body = re.search(r"^  o4 = 0;\n", hlsl, re.M)
  if body is None:
    raise ValueError("start of main not found")
  edits.append((body.end(), body.end(),
                "  const float3 _mod_sun = float3(dot(g_CameraParameter.m_ViewMatrix._m00_m01_m02, CUSTOM_PARALLAX_SUN),\n"
                "                                 dot(g_CameraParameter.m_ViewMatrix._m10_m11_m12, CUSTOM_PARALLAX_SUN),\n"
                "                                 dot(g_CameraParameter.m_ViewMatrix._m20_m21_m22, CUSTOM_PARALLAX_SUN));\n"))
  for start, end, text in sorted(edits, reverse=True):
    hlsl = hlsl[:start] + text + hlsl[end:]
  return '#include "materials/parallax.hlsli"\n' + hlsl


def ProcessOne(args: tuple[str, str, str | None, str, str, bool]) -> tuple[str, bytes | None, str | None]:
  """Returns (hash, bytecode, error); no bytecode and no error: not a parallax shader."""
  hash_str, cso_path, fxc_path, cache_dir, include_hash, dry_run = args
  cso_bytes = pathlib.Path(cso_path).read_bytes()
  actual_crc = zlib.crc32(cso_bytes) & 0xFFFFFFFF
  if actual_crc != int(hash_str, 16):
    return hash_str, None, f"CSO CRC32 mismatch: actual=0x{actual_crc:08X}"
  try:
    asm_text = shader_pack.DisassembleDxbc(cso_bytes)
    # By the game's step count or by the structure: a march with other numbers (game patch) must not
    # be skipped, the patcher refuses it.
    has_loop = re.search(r"^\s*loop", asm_text, re.M) is not None
    if not has_loop or not ("l(42.000000)" in asm_text or re.search(r"^\s*sample_d\w*\(", asm_text, re.M)):
      return hash_str, None, None
    patched = PatchParallaxHlsl(asm_to_hlsl.TranslateText(asm_text, pathlib.Path(cso_path).name, cso_bytes=cso_bytes))
  except Exception as e:
    return hash_str, None, f"patch: {e}"
  if dry_run:
    return hash_str, b"", None
  return hash_str, *shader_pack.CompileCachedPs50(
      shader_pack.PAK_TYPE_PARALLAX, fxc_path, pathlib.Path(cache_dir), GAME_DIR, hash_str, include_hash, patched)


def main() -> int:
  parser = argparse.ArgumentParser(description=__doc__)
  parser.add_argument("source_dir", type=pathlib.Path, help="Dump cso/ or asm/ folder")
  parser.add_argument("output_pak", type=pathlib.Path, help="Output .pak path (e.g. renodx/ffxiv-parallax.pak)")
  parser.add_argument("--dry-run", action="store_true", help="Translate and patch without running fxc")
  parser.add_argument("--fxc", type=str, default=None, help="Path to fxc.exe")
  parser.add_argument("--cache", type=pathlib.Path, default=None, help="Cache directory for compiled .cso files")
  parser.add_argument("--jobs", type=int, default=os.cpu_count() or 8, help="Parallel worker processes")
  parser.add_argument("--allow-removals", action="store_true",
                      help="Allow replacing an existing .pak even when hashes from the previous pack are missing")
  args = parser.parse_args()

  t0 = time.perf_counter()
  try:
    fxc_path = None if args.dry_run else shader_pack.ResolveFxc(args.fxc)
    versions = shader_pack.CheckAbi(shader_pack.PAK_TYPE_PARALLAX)
    cso_dir = args.source_dir if args.source_dir.name.lower() == "cso" else (args.source_dir.parent / "cso")
    if not cso_dir.is_dir():
      raise ValueError(f"DXBC cso folder not found at {cso_dir}")
    candidates = shader_pack.FindCandidates(cso_dir, "g_MaterialParameter", "g_SamplerNormalMap0")
    try:
      existing = shader_pack.ReadExistingPakHashes(args.output_pak, shader_pack.PAK_TYPE_PARALLAX, 0)
    except ValueError as e:
      if not args.allow_removals:
        raise ValueError(f"existing {args.output_pak} is invalid ({e}); pass --allow-removals to replace it") from e
      existing = None
  except ValueError as e:
    print(f"aborted: {e}", file=sys.stderr)
    return 1

  include_hash = shader_pack.HashDependencies([GAME_DIR / "materials" / "parallax.hlsli"], GAME_DIR, fxc_path)
  cache_dir = args.cache or (shader_pack.CACHE_ROOT / "parallax")
  cache_dir.mkdir(parents=True, exist_ok=True)

  results: list[tuple[int, int, bytes]] = []
  errors: list[str] = []
  work = [(h, p, fxc_path, str(cache_dir), include_hash, args.dry_run) for h, p in candidates]
  with concurrent.futures.ProcessPoolExecutor(max_workers=args.jobs) as executor:
    for hash_str, blob, error in executor.map(ProcessOne, work, chunksize=4):
      if error is not None:
        errors.append(f"{hash_str}: {error}")
      elif blob is not None:
        results.append((int(hash_str, 16), 0, blob))

  removed = sorted((existing or set()) - {crc32 for crc32, _, _ in results})
  if removed and not args.allow_removals:
    errors.append(f"{len(removed)} shader(s) of the existing pack are missing (--allow-removals): "
                  + ", ".join(f"0x{h:08X}" for h in removed[:10]))
  if errors or not results:
    print(f"aborted: {len(errors)} error(s), {len(results)} shader(s)", file=sys.stderr)
    for line in errors[:20]:
      print("  " + line, file=sys.stderr)
    return 1
  if args.dry_run:
    print(f"dry-run OK: {len(results)} parallax shaders patched in {time.perf_counter() - t0:.1f}s")
    return 0
  uncompressed_bytes, total_bytes = shader_pack.WritePak(
      args.output_pak, results, shader_pack.PAK_TYPE_PARALLAX, 0, versions)
  print(f"Wrote {args.output_pak} v{versions[0]}.{versions[1]}: {len(results)} shaders, "
        f"{uncompressed_bytes / 1e6:.2f} MB -> {total_bytes / 1e6:.2f} MB in {time.perf_counter() - t0:.1f}s")
  return 0


if __name__ == "__main__":
  sys.exit(main())
