#!/usr/bin/env python3
"""Checks that build_parallax_pack.py refuses parallax shaders it would patch wrongly.

Translates some parallax shaders of the dump, breaks each in every way below (what a game patch could
change) and fails when PatchParallaxHlsl still accepts one. Run it after changes to the patcher.

Usage:
  python test_parallax_patcher.py <cso folder> [--shaders <N>]
"""

import argparse
import collections
import pathlib
import re
import sys

SCRIPT_DIR = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(SCRIPT_DIR))
import asm_to_hlsl
import build_parallax_pack as builder
import shader_pack

PAT_CALL = re.compile(
    r"TraceParallax\(\n *(?P<map>\w+), \w+, (?P<uv>\S+), (?P<ddx>\S+), (?P<ddy>\S+),\n"
    r" *float3\(dot\((?P<x>\S+), \S+\), dot\((?P<y>\S+), \S+\), dot\((?P<n>\S+), \S+\)\),\n"
    r".*\n *(?P<ndv>\S+), \S+, (?P<weight>\S+)\);")


def Assign(hlsl: str, position: int, operand: str, value: str = "0.5") -> str:
  """hlsl with an assignment to the operand in front of the line at position."""
  register, components = operand.lstrip("-").split(".")
  line = hlsl.rindex("\n", 0, position + 1) + 1
  return f"{hlsl[:line]}{register}.{components} = (float{len(components)})({value});\n{hlsl[line:]}"


def Mutations(hlsl: str) -> list[tuple[str, str]]:
  """(what was broken, the broken shader)"""
  calls = list(PAT_CALL.finditer(builder.PatchParallaxHlsl(hlsl)))
  loops = list(builder.PAT_LOOP.finditer(hlsl))
  if not calls or len(calls) != len(loops):
    raise ValueError(f"{len(calls)} calls for {len(loops)} loops")
  mutations = [("step count", hlsl.replace("* 42.0 +", "* 48.0 +"))]
  starts = []
  for index, (call, loop) in enumerate(zip(calls, loops)):
    start = next(m.start() for m in builder.PAT_CONDITION.finditer(hlsl, 0, loop.start())
                 if builder.BlockEnd(hlsl, m.start()) > loop.end())
    starts.append(start)
    end = builder.BlockEnd(hlsl, start)
    block = hlsl[start:end]
    inside = hlsl.index("\n", start) + 1
    axes = start + builder.PAT_AXES.search(block).start()
    height = start + builder.PAT_HEIGHT.search(block).start()
    march = start + builder.PAT_START.search(block).start()
    for name, use in (("x", axes), ("y", axes), ("n", axes), ("ddx", height), ("ddy", height), ("uv", march), ("ndv", inside)):
      operand = call[name]
      mutations += [
          (f"{name} overwritten at the start", Assign(hlsl, inside, operand)),
          (f"{name} overwritten before its use", Assign(hlsl, use, operand)),
          (f"one component of {name} overwritten", Assign(hlsl, use, operand.split(".")[0] + "." + operand[-1])),
      ]
    parameter = f"g_MaterialParameter[{14 + index}]"
    mutations += [
        ("depth of the other layer", hlsl[:start] + block.replace(parameter, f"g_MaterialParameter[{15 - index}]") + hlsl[end:]),
        ("height map of the other layer",
         hlsl[:start] + block.replace(f"NormalMap{index}", f"NormalMap{1 - index}") + hlsl[end:]),
    ]
  if len(calls) == 2:
    first, second = calls[0]["weight"], calls[1]["weight"]
    complement = f"  {first} = -{second} + 1.0;"
    use = hlsl.index(f" = -{first} + 1.0;", starts[0])
    second_inside = hlsl.index("\n", starts[1]) + 1
    mutations += [
        ("weights not complementary", hlsl.replace(complement, f"  {first} = -{second} + 0.9;")),
        ("first weight changed in its block", Assign(hlsl, use, first, f"{first} * 0.5")),
        ("first weight changed between the layers", Assign(hlsl, starts[1], first, f"{first} * 0.5")),
        ("first weight changed in the second block", Assign(hlsl, second_inside, first, f"{first} * 0.5")),
        ("second weight changed in the first block", Assign(hlsl, use, second, f"{second} * 0.5")),
        ("second weight changed between the layers", Assign(hlsl, starts[1], second, f"{second} * 0.5")),
    ]
  return mutations


def main() -> int:
  parser = argparse.ArgumentParser(description=__doc__)
  parser.add_argument("cso_dir", type=pathlib.Path, help="Dump cso/ folder")
  parser.add_argument("--shaders", type=int, default=30, help="How many shaders, spread over the dump")
  args = parser.parse_args()

  candidates = shader_pack.FindCandidates(args.cso_dir, "g_MaterialParameter", "g_SamplerNormalMap0")
  refused: collections.Counter[str] = collections.Counter()
  accepted: list[str] = []
  tested = 0
  layers: collections.Counter[int] = collections.Counter()
  step = max(len(candidates) // args.shaders, 1)
  for first in range(0, len(candidates), step):
    for hash_str, path in candidates[first:first + step]:
      cso_bytes = pathlib.Path(path).read_bytes()
      asm_text = shader_pack.DisassembleDxbc(cso_bytes)
      if "l(42.000000)" in asm_text and re.search(r"^\s*loop", asm_text, re.M):
        break
    else:
      continue
    hlsl = asm_to_hlsl.TranslateText(asm_text, hash_str, cso_bytes=cso_bytes)
    tested += 1
    layers[len(builder.PAT_LOOP.findall(hlsl))] += 1
    for name, broken in Mutations(hlsl):
      if broken == hlsl:
        accepted.append(f"{hash_str}: {name}: nothing changed, the test is outdated")
        continue
      try:
        builder.PatchParallaxHlsl(broken)
        accepted.append(f"{hash_str}: {name}")
      except ValueError:
        refused[name] += 1

  for line in accepted[:20]:
    print(f"ACCEPTED {line}", file=sys.stderr)
  print(f"{tested} shaders ({layers[1]} with one layer, {layers[2]} with two), {len(refused)} kinds of changes: "
        f"{refused.total()} refused, {len(accepted)} accepted")
  return 1 if accepted or not layers[1] or not layers[2] else 0


if __name__ == "__main__":
  sys.exit(main())
