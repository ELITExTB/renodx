#!/usr/bin/env python3
"""Generates the game shader variants the mod patches straight from the disassembly.

Every family is translated by asm_to_hlsl.py, never from a decompile (3Dmigoto can get swizzles and
input masks wrong without any error), then patched in exactly one place:

- irises (irises/, irises.hpp), reactive pupils: the iris shaders remap the iris texture radially,
  the distance from the iris center normalized to 1 at the edge (m_IrisParam.xy, the iris radius)
  raised to m_IrisParam.z. The edge stays; a larger exponent widens the pupil. Scaled by
  CUSTOM_PUPIL_SCALE (pupils.hpp). Variants: m_IrisParam read with a dynamic index (the eye) and no
  g_SamplerLightDiffuse (G-buffer and forward passes; the composite pass after the lighting uses the
  remapped coordinates only for masks).
- ao_masks (ao_masks/, ao_masks.hpp), light pre-pass masks that multiply in the AO (lamp shadow
  masks with g_OmniShadowParam, occlusion volume masks): with the sky occlusion the AO's x holds the
  sky term, which is for the ambient light only; they read y (the AO without it) instead, like the
  generated lights (generate_point_lights.py). Variants: g_LightParam and g_SamplerOcclusion with a
  single output (the lights write two).

Usage: python generate_from_asm.py <asm folder>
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


def IsShadowedSun(text):
  # The light pre-pass sun with the directional shadow mask (opaque, semi transparent, underwater; with
  # 0 to 3 fake specular lights). Its shadow and N.L are patched for the contact shadows and the diffuse
  # BRDF (in 7.x these were hand ported from the 3Dmigoto decompile).
  return ("g_SamplerShadowMask" in text and "g_LightParam" in text
          and len(re.findall(r"^dcl_output o\d", text, re.M)) == 2)


REG = r"r\d+"


def PatchSun(source, text):
  # Inside the branch that lights the pixel: the squared shadows (x diffuse, y specular), then the sun's
  # N.L with the view space normal. The contact shadows multiply into both shadows there (squared,
  # like the game's sun shadow), N.L feeds the diffuse BRDF.
  n_dot_l = re.search(rf"\n    ({REG})\.xy = ({REG})\.xy \* \2\.xy;\n(?:    (?!\1\.)[^\n]*\n){{0,8}}?"
                      rf"(    \1\.z = saturate\(dot\(({REG})\.xyz, g_LightParam\.m_Direction\.xyz\)\);)", source)
  # View space position: after the m_InverseProjectionMatrix rows, unchanged up to N.L.
  position = re.search(rf"m_InverseProjectionMatrix\._m30_m31_m32_m33, {REG}\.xyzw\);\n  ({REG})\.xyz = {REG}\.xyz / {REG}\.zzz;", source)
  if not (n_dot_l and position):
    return source, 0
  nl, n, p = n_dot_l.group(1), n_dot_l.group(4), position.group(1)
  if re.search(rf"\n\s*{p}\.[xyzw]*[xyz][xyzw]* =", source[position.end():n_dot_l.start()]):
    return source, 0  # the position register is reused before N.L
  # The diffuse light: squared shadow x N.L.
  diffuse = f"{nl}.xxx * {nl}.zzz;"
  if source.count(diffuse) != 1:
    return source, 0
  source = source.replace(diffuse, f"(brdf_set ? brdf_factor : {nl}.zzz) * {nl}.xxx;  // mod: diffuse BRDF")
  source = source.replace(n_dot_l.group(3), n_dot_l.group(3) + "\n"
                          f"    if ({nl}.x + {nl}.y > 0.f) {{  // mod: contact shadows, squared like the sun shadows\n"
                          f"      float contact = ScreenSpaceShadow(v0.xy, {p}.xyz, {n}.xyz, g_LightParam.m_Direction.xyz);\n"
                          f"      {nl}.xy *= contact * contact;\n"
                          f"    }}\n"
                          f"    brdf_factor = DiffuseBrdfFactor({n}.xyz, {p}.xyz, g_LightParam.m_Direction.xyz, brdf_roughness, brdf_albedo, {nl}.z);  // mod\n"
                          f"    brdf_set = true;", 1)
  main = re.search(r"\n\{\n(  float4 r0 = 0[^\n]*\n)", source)
  source = source.replace("\n#define cmp -\n", "\n#include \"../diffuse_brdf.hlsli\"\n#include \"../screen_space_shadows.hlsli\"\n\n#define cmp -\n", 1)
  source = source.replace(main.group(0), main.group(0)
                          + "  // Diffuse BRDF inputs (mod): roughness (G-buffer 1 .y) and base color (G-buffer 2, squared like the game).\n"
                            "  float2 brdf_uv = v0.xy * g_CommonParameter.m_RenderTarget.xy + g_CommonParameter.m_RenderTarget.zw;\n"
                            "  float brdf_roughness = g_SamplerGBuffer1_T.SampleLevel(g_SamplerGBuffer1_S_s, brdf_uv, 0).y;\n"
                            "  float3 brdf_albedo = g_SamplerGBuffer2_T.SampleLevel(g_SamplerGBuffer2_S_s, brdf_uv, 0).xyz;\n"
                            "  brdf_albedo *= brdf_albedo;\n"
                            "  float3 brdf_factor = 0;\n"
                            "  bool brdf_set = false;\n", 1)
  return source, 1


def IsAoMask(text):
  return ("g_LightParam" in text and "g_SamplerOcclusion" in text
          and len(re.findall(r"^dcl_output o\d", text, re.M)) == 1)


def PatchAoMask(source, text):
  return re.subn(r"(g_SamplerOcclusion_T\.Sample\(g_SamplerOcclusion_S_s, [^;]*\))\.x;", r"\1.y;", source)


FAMILIES = [
    {
        "name": "suns",
        "prefix": "SunLight",
        "select": IsShadowedSun,
        "patch": PatchSun,
        "preamble": "// Light pre-pass sun with the directional shadow mask. Changes: contact shadows multiplied into the\n"
                    "// sun shadow (screen_space_shadows.hlsli), the diffuse N.L replaced by the selected diffuse BRDF\n"
                    "// (diffuse_brdf.hlsli). Always replaced; the material G-buffers are captured at its draw.\n",
        "summary": "light pre-pass suns with contact shadows and the diffuse BRDF",
    },
    {
        "name": "irises",
        "prefix": "Iris",
        "select": IsIris,
        "patch": PatchIris,
        "preamble": "// Iris shader (reactive pupils, pupils.hpp). Only change: the exponent of the radial iris remap,\n"
                    "// m_IrisParam[eye].z, is scaled by CUSTOM_PUPIL_SCALE (1 = vanilla).\n",
        "summary": "iris shaders with the reactive pupils",
    },
    {
        "name": "ao_masks",
        "prefix": "Mask",
        "select": IsAoMask,
        "patch": PatchAoMask,
        "preamble": "// Light pre-pass mask (lamp shadow or occlusion volume). Only change: it multiplies in the AO\n"
                    "// without the sky occlusion (y) instead of the one with it (x).\n",
        "summary": "light pre-pass masks reading the AO without the sky occlusion",
    },
]


def main() -> int:
  if len(sys.argv) < 2:
    print(__doc__)
    return 1
  paths = sorted(pathlib.Path(sys.argv[1]).glob("0x*.ps_5_0.asm"), key=lambda p: p.name.upper())
  for family in FAMILIES:
    out_dir = GAME_DIR / family["name"]
    out_dir.mkdir(exist_ok=True)
    hashes, failed = [], []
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
      (out_dir / f"{family['prefix']}_{crc}.ps_5_0.hlsl").write_text(
          f"// Generated by scripts/generate_from_asm.py from the game's disassembly (asm_to_hlsl.py).\n"
          f"{family['preamble']}#include \"../shared.h\"\n\n{source}")
      slot = re.search(r"// g_ShaderTypeParameter \(b(\d+)\)", source)
      hashes.append((crc, int(slot.group(1)) if slot else 255))

    current = {f"{family['prefix']}_{crc}.ps_5_0.hlsl" for crc, _ in hashes}
    removed = 0
    for old in out_dir.glob(f"{family['prefix']}_0x*.ps_5_0.hlsl"):
      if old.name not in current:
        old.unlink()
        removed += 1

    entries = "".join(f"    {{{h}, __{h}, {types}u}},\n" for h, types in hashes)
    (GAME_DIR / f"{family['name']}.hpp").write_text(
        f"// Generated by scripts/generate_from_asm.py: {family['summary']} ({family['name']}/*.hlsl).\n"
        f"// {len(hashes)} variants: hash, code, constant buffer register of g_ShaderTypeParameter\n"
        "// (shader_types.hpp, 255: none).\n"
        "#pragma once\n\n#include \"./shader_types.hpp\"\n\n"
        f"namespace {family['name']} {{\n"
        "inline const shader_types::GeneratedShader kShaders[] = {\n"
        f"{entries}}};\n}}  // namespace {family['name']}\n")

    print(f"{family['name']}: {len(hashes)} generated, {removed} old ones removed")
    for line in failed:
      print("  failed: " + line)
  return 0


if __name__ == "__main__":
  sys.exit(main())
