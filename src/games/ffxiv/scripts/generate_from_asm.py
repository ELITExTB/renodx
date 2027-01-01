#!/usr/bin/env python3
"""Generates the game shader variants the mod patches straight from the disassembly.

Every family is translated by asm_to_hlsl.py, never from a decompile (3Dmigoto can get swizzles and
input masks wrong without any error), then patched in exactly one place:

- irises (materials/irises/, materials/irises.hpp), reactive pupils: the iris shaders remap the iris texture radially,
  the distance from the iris center normalized to 1 at the edge (m_IrisParam.xy, the iris radius)
  raised to m_IrisParam.z. The edge stays; a larger exponent widens the pupil. Scaled by
  CUSTOM_PUPIL_SCALE (pupils.hpp). Variants: m_IrisParam read with a dynamic index (the eye) and no
  g_SamplerLightDiffuse (G-buffer and forward passes; the composite pass after the lighting uses the
  remapped coordinates only for masks).
- ao_masks (ao/ao_masks/, ao/ao_masks.hpp), light pre-pass masks that multiply in the AO (lamp shadow
  masks with g_OmniShadowParam, occlusion volume masks): with the sky occlusion the AO's x holds the
  sky term, which is for the ambient light only; they read y (the AO without it) instead, like the
  generated lights (generate_point_lights.py). Variants: g_LightParam and g_SamplerOcclusion with a
  single output (the lights write two).
- rain (materials/rain/, materials/rain.hpp) and snow (materials/snow/, materials/snow.hpp): the drops with
  their splashes, and the flakes, end where a roof is above them, the splashes also on the puddles
  (materials/rain_cover.hlsli). Variants:
  g_RoofSampler (the game's own, coarse roof map), snow with g_AnimSampler but no g_SamplerShadow (the ones
  that take shadows are falling leaves and the like); the two splash shaders have cParam and sSampler3 but no sky.

Nothing is written when a family is empty (wrong folder), a shader fails or existing variants would be
removed; --allow-removals accepts the last (a game patch).

Usage: python generate_from_asm.py [--allow-removals] <asm folder>
"""

import pathlib
import re
import sys

import asm_to_hlsl

GAME_DIR = pathlib.Path(__file__).resolve().parent.parent


def IsIris(text):
  if "m_IrisParam" not in text or "g_SamplerLightDiffuse" in text:
    return False
  binding = re.search(r"^// g_InstanceParameter\s+cbuffer\s+NA\s+NA\s+cb(\d+)", text, re.M)
  return binding is not None and re.search(rf"cb{binding.group(1)}\[r\d\.[xyzw] \+ 7\]", text) is not None


def PatchIris(source, text):
  # m_IrisParam starts at register 7 of g_InstanceParameter; .z is the exponent.
  slot = re.search(r"^// g_InstanceParameter\s+cbuffer\s+NA\s+NA\s+cb(\d+)", text, re.M).group(1)
  return re.subn(rf"(cb{slot}\[asint\(r\d\.[xyzw]\) \+ 7\]\.z)", r"(\1 * CUSTOM_PUPIL_SCALE)", source)


def IsAoMask(text):
  return ("g_LightParam" in text and "g_SamplerOcclusion" in text
          and len(re.findall(r"^dcl_output o\d", text, re.M)) == 1)


def PatchAoMask(source, text):
  return re.subn(r"(g_SamplerOcclusion_T\.Sample\(g_SamplerOcclusion_S_s, [^;]*\))\.x;", r"\1.y;", source)


def IsFalling(text):  # snow, leaves, ...
  return "g_RoofSampler.T" in text and "g_AnimSampler.T" in text


def IsSnow(text):
  return IsFalling(text) and "g_SamplerShadow.T" not in text


def IsRain(text):
  return ("g_RoofSampler.T" in text and not IsFalling(text)) or ("sSampler3.T" in text and "cParam" in text and "sSky.T" not in text)


def PatchRain(source, text):
  main = source.index("void main(")
  position = re.search(r"float4 (\w+) : SV_Position\w*", source[main:], re.I)
  body = source.index("{", main)
  end = source.rindex("  return;")
  outputs = re.findall(r"out \w+ (\w+) : (\w+)", source[main:body])
  if (position is None or source[end:].split() != ["return;", "}"] or source.count("return;", main) != 1
      or outputs not in ([("o0", "SV_TARGET0")], [("o0", "SV_TARGET0"), ("o1", "SV_TARGET1")])):
    return source, 0
  cover = "RainCover" if "g_RoofSampler.T" in text else "SplashCover"
  # Straight alpha blending: the alpha is enough, in the depth of field's second target too.
  return (f'#include "../rain_cover.hlsli"\n\n{source[:body + 1]}\n'
          f"  const float rain_cover = {cover}({position.group(1)}.xyz);\n  if (rain_cover >= 1.f) discard;\n"
          + source[body + 1:end] + f"  o0.xyz = LitRain(o0.xyz, {position.group(1)}.xyz);\n"
          + "".join(f"  {output}.w *= 1.f - rain_cover;\n" for output, _ in outputs)
          + source[end:]), 1


FAMILIES = [
    {
        "name": "irises",
        "folder": "materials",
        "prefix": "Iris",
        "select": IsIris,
        "patch": PatchIris,
        "preamble": "// Iris shader (reactive pupils, pupils.hpp). Only change: the exponent of the radial iris remap,\n"
                    "// m_IrisParam[eye].z, is scaled by CUSTOM_PUPIL_SCALE (1 = vanilla).\n",
        "summary": "iris shaders with the reactive pupils",
    },
    {
        "name": "ao_masks",
        "folder": "ao",
        "prefix": "Mask",
        "select": IsAoMask,
        "patch": PatchAoMask,
        "preamble": "// Light pre-pass mask (lamp shadow or occlusion volume). Only change: it multiplies in the AO\n"
                    "// without the sky occlusion (y) instead of the one with it (x).\n",
        "summary": "light pre-pass masks reading the AO without the sky occlusion",
    },
    {
        "name": "rain",
        "folder": "materials",
        "prefix": "Rain",
        "select": IsRain,
        "patch": PatchRain,
        "preamble": "// Rain or its splashes. Only changes: nothing where a roof is above it, no splashes on puddles, lit by\n"
                    "// the lamps (rain_light.hpp).\n",
        "summary": "rain and its splashes, lit by the lamps, ending under roofs",
    },
    {
        "name": "snow",
        "folder": "materials",
        "prefix": "Snow",
        "select": IsSnow,
        "patch": PatchRain,
        "preamble": "// Snow flakes. Only changes: nothing where a roof is above them, lit by the lamps (rain_light.hpp).\n",
        "summary": "snow flakes, lit by the lamps, ending under roofs",
    },
]


def main() -> int:
  allow_removals = "--allow-removals" in sys.argv[1:]
  folders = [arg for arg in sys.argv[1:] if arg != "--allow-removals"]
  if len(folders) != 1 or folders[0].startswith("-"):
    print(__doc__)
    return 1
  paths = sorted(pathlib.Path(folders[0]).glob("0x*.ps_5_0.asm"), key=lambda p: p.name.upper())
  outputs = []  # (family, folder, header, hash -> HLSL source)
  problems = []
  for family in FAMILIES:
    out_dir = GAME_DIR / family["folder"] / family["name"]
    header = GAME_DIR / family["folder"] / f"{family['name']}.hpp"
    sources = {}
    failed = []
    for path in paths:
      text = path.read_text(errors="replace")
      if not family["select"](text):
        continue
      crc = "0x" + path.name[2:10].upper()
      try:
        source = asm_to_hlsl.TranslateText(text, path.name)
      except (asm_to_hlsl.TranslateError, KeyError, IndexError, ValueError) as error:
        failed.append(f"{crc}: {error}")
        continue
      source, count = family["patch"](source, text)
      if count != 1:
        failed.append(f"{crc}: {count} patch sites")
        continue
      sources[crc] = source
    problems += [f"{family['name']}: failed {line}" for line in failed]
    if not sources and not failed:
      problems.append(f"{family['name']}: no shaders found in {folders[0]} (it has to be the asm folder)")
    existing = {old.name[len(family["prefix"]) + 1:][:10] for old in out_dir.glob(f"{family['prefix']}_0x*.ps_5_0.hlsl")}
    if header.exists():
      existing.update(re.findall(r"\{(0x[0-9A-F]{8}),", header.read_text(errors="replace")))
    removed = sorted(existing - sources.keys())
    if removed and not allow_removals:
      problems.append(f"{family['name']}: {len(removed)} existing variant(s) would be removed (--allow-removals "
                      f"accepts that): {', '.join(removed[:20])}{' ...' if len(removed) > 20 else ''}")
    outputs.append((family, out_dir, header, sources))

  if problems:
    print("aborted before writing:", file=sys.stderr)
    for line in problems:
      print("  " + line, file=sys.stderr)
    return 1

  for family, out_dir, header, sources in outputs:
    out_dir.mkdir(exist_ok=True)
    for crc, source in sources.items():
      (out_dir / f"{family['prefix']}_{crc}.ps_5_0.hlsl").write_text(
          f"// Generated by scripts/generate_from_asm.py from the game's disassembly (asm_to_hlsl.py).\n"
          f"{family['preamble']}#include \"../../shared.h\"\n\n{source}")

    current = {f"{family['prefix']}_{crc}.ps_5_0.hlsl" for crc in sources}
    removed = 0
    for old in out_dir.glob(f"{family['prefix']}_0x*.ps_5_0.hlsl"):
      if old.name not in current:
        old.unlink()
        removed += 1

    entries = "".join(f"    {{{h}, __{h}}},\n" for h in sources)
    header.write_text(
        f"// Generated by scripts/generate_from_asm.py: {family['summary']} ({family['name']}/*.hlsl).\n"
        f"// {len(sources)} variants.\n"
        "#pragma once\n\n#include <cstdint>\n#include <span>\n#include <utility>\n\n"
        f"namespace {family['name']} {{\n"
        "inline const std::pair<uint32_t, std::span<const uint8_t>> kShaders[] = {\n"
        f"{entries}}};\n}}  // namespace {family['name']}\n")

    print(f"{family['name']}: {len(sources)} generated, {removed} old ones removed")
  return 0


if __name__ == "__main__":
  sys.exit(main())
