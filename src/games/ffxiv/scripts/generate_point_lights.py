#!/usr/bin/env python3
"""Generates the light pre-pass light wrappers in point_lights/ and point_lights.hpp.

FFXIV draws every point, spot and area light of the light pre-pass with its own pixel shader
permutation (1640 as of 7.x). The mod wraps each of them: the original shader becomes LightMain(),
and a new main() scales its output by the diffuse BRDF (point_light_common.hlsli) and by the
contact shadows (screen_space_shadows.hlsli).

Usage after a game patch:
  1. Dump the game's shaders with the RenoDX DevKit and decompile them with 3Dmigoto
     (cmd_Decompiler.exe -D *.cso), so the folder holds 0x????????.ps_5_0.hlsl files.
     3Dmigoto fails on about half of the light shaders. Translate their disassembly (the DevKit's
     .asm dump) with asm_to_hlsl.py: python asm_to_hlsl.py <asm folder> <out folder> g_LightParam
  2. python generate_point_lights.py [--allow-removals] <decompiled folder> [<translated folder> ...]
     Writes point_lights/Light_0x????????.ps_5_0.hlsl and point_lights.hpp next to this folder.
     A hash in several folders is taken from the first one that generates cleanly. If existing
     light or sun hashes would be dropped (e.g. partial dump folder), the script aborts before
     modifying anything unless --allow-removals is passed.
  3. Build the ffxiv target. A shader that fails to compile usually means 3Dmigoto produced a
     new decompile quirk; extend FixDecompile() below.

Selection (a light pre-pass light shader):
  - reads g_LightParam, writes two targets (LightDiffuse, LightSpecular),
  - samples the depth and G-buffer 0,
  - is not one of the sun shaders (cloud shadow / directional shadow / underwater / fake specular
    params, those are hand ported in the game folder),
  - scales by m_DiffuseColor.
"""

import pathlib
import re
import sys

GAME_DIR = pathlib.Path(__file__).resolve().parent.parent
OUT_DIR = GAME_DIR / "point_lights"
HEADER = GAME_DIR / "point_lights.hpp"

SUN_MARKERS = re.compile(r"g_CloudShadowSampler|g_DirectionalShadowParameter|g_UnderWaterParam|g_FakeSpecularParam")
DIRECTIONAL = re.compile(r"saturate\(dot\([^)]*-g_LightParam\.m_Direction")
# The sun's N.L: +m_Direction (local directional lights use -m_Direction, point/spot lights m_Position).
SUN_DIRECTION = re.compile(r"saturate\(dot\([^)]*(?<!-)g_LightParam\.m_Direction")


def IsShadowlessSun(src: str) -> bool:
  """Sun variants without the directional shadow map (no cloud/directional shadow): with fake specular
  lights, underwater, or plain (the sun's +m_Direction N.L and no light position)."""
  plain = SUN_DIRECTION.search(src) is not None and "g_LightParam.m_Position" not in src
  return ("g_LightParam" in src and ("g_FakeSpecularParam" in src or "g_UnderWaterParam" in src or plain)
          and "SV_TARGET1" in src
          and "g_CloudShadowSampler" not in src and "g_DirectionalShadowParameter" not in src
          and re.search(r"\bg_SamplerGBuffer1[._]T\b", src) is not None)


def IsLightShader(src: str) -> bool:
  return ("g_LightParam" in src and "SV_TARGET1" in src and "g_SamplerDepth" in src
          and re.search(r"\bg_SamplerGBuffer[._]T\b", src) is not None
          and re.search(r"m_DiffuseColor\.xyz \*|\* g_LightParam\.m_DiffuseColor\.xyz", src) is not None
          and not SUN_MARKERS.search(src))


def FixDecompile(src: str) -> str:
  # 3Dmigoto names resources "g_Foo.T" / "g_Foo.S", which isn't valid HLSL.
  declared = set(re.findall(
      r"(?:Texture\w*(?:<[^>]*>)?|SamplerState|SamplerComparisonState)\s+([A-Za-z_]\w*)\.(\w+)\s*:", src))
  for base, suffix in declared:
    src = src.replace(f"{base}.{suffix}", f"{base}_{suffix}")
  # Struct cbuffers come out as "g_X.g_X.member".
  src = re.sub(r"\b(g_\w+)\.\1\.", r"\1.", src)
  # The AO (g_SamplerOcclusion) holds the game's layout x = y = AO; with the mod's full res AO y is the
  # AO without sky occlusion (ao_full_temporal), which must not darken lamps: lights read y.
  src = re.sub(r"(g_SamplerOcclusion_T\.Sample\(g_SamplerOcclusion_S_s, r\d+\.[xyzw]{2}\))\.x\b", r"\1.y", src)
  # g_OmniShadowParam is an array of structs { float4x4 m_ViewProjectionMatrix[4]; float4 m_Resolution;
  # float4 m_ShadowTexCoordMinMax[4]; }. 3Dmigoto turns the dynamic register indexing into an index
  # of the outer array; the game indexes the members of element 0.
  src = re.sub(r"g_OmniShadowParam\[(r\d\.[xyzw])/4\]\.(_m\d0_m\d1_m\d2_m\d3)",
               r"g_OmniShadowParam[0].m_ViewProjectionMatrix[(uint)(\1)/4].\2", src)
  src = re.sub(r"g_OmniShadowParam\[(r\d\.[xyzw])\]\.m_ShadowTexCoordMinMax\[0\]",
               r"g_OmniShadowParam[0].m_ShadowTexCoordMinMax[(uint)(\1)]", src)
  return src


# View space position and normal of the pixel (pos, n); uv must already be declared.
# normal_expr is either the preloaded gbuffer0.xyz (local lights) or the G-buffer 0 fetch (suns).
POSITION_AND_NORMAL = """  float depth = g_SamplerDepth_T.SampleLevel(g_SamplerDepth_S_s, uv, 0).x;
  float4 clip_pos = float4(v0.xy * g_CommonParameter.m_Viewport.xy + g_CommonParameter.m_Viewport.zw, max(9.99999997e-007, depth), 1);
  float4 view_pos = float4(dot(g_CameraParameter.m_InverseProjectionMatrix._m00_m01_m02_m03, clip_pos),
                           dot(g_CameraParameter.m_InverseProjectionMatrix._m10_m11_m12_m13, clip_pos),
                           dot(g_CameraParameter.m_InverseProjectionMatrix._m20_m21_m22_m23, clip_pos),
                           dot(g_CameraParameter.m_InverseProjectionMatrix._m30_m31_m32_m33, clip_pos));
  float3 pos = view_pos.xyz / view_pos.w;
  float3 n = {normal_expr} - 0.5;
  n = normalize(float3(dot(g_CameraParameter.m_ViewMatrix._m00_m01_m02, n),
                       dot(g_CameraParameter.m_ViewMatrix._m10_m11_m12, n),
                       dot(g_CameraParameter.m_ViewMatrix._m20_m21_m22, n)));
"""

WRAPPER = """
#include "../screen_space_shadows.hlsli"

{attributes}void main({params}) {{
  LightMain({args});
  // Unlit pixels (outside the light volume / shadowed) need neither BRDF nor contact shadows.
  [branch]
  if (all(o0.xyz <= 0.f) && all(o1.xyz <= 0.f)) return;
  const bool need_brdf_or_sss = CUSTOM_BRDF_DIFFUSE != 0.f
      || (CUSTOM_SSS != 0.f && CUSTOM_SSS_POINT_LIGHTS != 0.f && CUSTOM_SSS_STRENGTH > 0.f);
  // Replaced only to read the AO without sky occlusion (no BRDF, no contact shadows, vanilla specular):
  // exit before fetching G-buffer 0 or depth.
  if (!need_brdf_or_sss && CUSTOM_POINT_LIGHT_SPECULAR >= 1.f) return;
  float2 uv = v0.xy * g_CommonParameter.m_RenderTarget.xy + g_CommonParameter.m_RenderTarget.zw;
  float4 gbuffer0 = g_SamplerGBuffer_T.SampleLevel(g_SamplerGBuffer_S_s, uv, 0);
  if ({specular_cond}) o1 *= PointLightSpecularScale(gbuffer0, uv);
  if (!need_brdf_or_sss) return;
""" + POSITION_AND_NORMAL + """  if (any(o0.xyz > 0.f)) o0.xyz *= PointLightBrdfScale(n, pos, {brdf_light}, uv);
  // mod: contact shadows (diffuse + specular)
  float contact = ScreenSpaceShadowLight(v0.xy, pos, n, {sss_light}, {directional});
  o0.xyz *= contact;
  o1 *= contact;
  if (CUSTOM_SSS_POINT_LIGHTS == 2.f) {{  // debug: the contact shadow mask (white = lit)
    o0.xyz = contact.xxx;
    o1 = 0.f;
  }}
}}
"""


SUN_WRAPPER = """
#include "../screen_space_shadows.hlsli"

{attributes}void main({params}) {{
  LightMain({args});
  [branch]
  if (all(o0.xyz <= 0.f) && all(o1.xyz <= 0.f)) return;
  float2 uv = v0.xy * g_CommonParameter.m_RenderTarget.xy + g_CommonParameter.m_RenderTarget.zw;
""" + POSITION_AND_NORMAL + """
  float3 albedo = g_SamplerGBuffer2_T.SampleLevel(g_SamplerGBuffer2_S_s, uv, 0).xyz;
  o0.xyz *= DiffuseBrdfScale(n, pos, g_LightParam.m_Direction.xyz,
                             g_SamplerGBuffer1_T.SampleLevel(g_SamplerGBuffer1_S_s, uv, 0).y, albedo * albedo);
  // mod: contact shadows, squared like the game's sun shadows (see ScreenSpaceShadow)
  float contact = ScreenSpaceShadow(v0.xy, pos, n, g_LightParam.m_Direction.xyz);
  contact *= contact;
  o0.xyz *= contact;
  o1.xyz *= contact;
}}
"""


def Generate(src: str, sun: bool = False) -> str | None:
  src = FixDecompile(src)
  match = re.search(r"void main\((.*?)\)\s*\{", src, re.S)
  if not match:
    return None
  params = match.group(1)
  names = [re.match(r"(?:out\s+)?\w+\s+(\w+)\s*:", p.strip()) for p in params.split(",")]
  if not all(names):
    return None
  names = [n.group(1) for n in names]
  if names[0] != "v0" or "o0" not in names or "o1" not in names:
    return None

  directional = DIRECTIONAL.search(src) is not None
  # The entry point attribute (asm_to_hlsl.py keeps it) moves to the wrapper's main().
  head = src[:match.start()]
  attributes = ""
  if head.rstrip().endswith("[earlydepthstencil]"):
    attributes = "[earlydepthstencil]\n"
    head = head.rstrip()[:-len("[earlydepthstencil]")]
  body = head + "void LightMain(" + params + ") {" + src[match.end():]
  kind = "sun without shadow map" if sun else ("directional/plane" if directional else "point/spot")
  header = (f"// Light pre-pass light ({kind}), "
            "generated by scripts/generate_point_lights.py from the 3Dmigoto decompile\n"
            "// or the asm_to_hlsl.py translation.\n"
            + ("// Always replaced: the output is scaled by the diffuse BRDF / Lambert (point_light_common.hlsli)\n"
               "// and by the sun contact shadows (screen_space_shadows.hlsli).\n" if sun else
               "// Replaces the original shader when a diffuse BRDF other than Lambert, Point Light Specular,\n"
               "// point light contact shadows or sky occlusion are enabled: the output is scaled by BRDF /\n"
               "// Lambert and PointLightSpecularScale (point_light_common.hlsli) and by the contact shadows\n"
               "// (screen_space_shadows.hlsli).\n")
            + '#include "../point_light_common.hlsli"\n')
  has_semi_transparency = "g_LightDrawParam.SemiTransparency" in src
  specular_cond = ("any(o1.xyz > 0.f) && g_LightDrawParam.SemiTransparency == 0.f"
                   if has_semi_transparency else "any(o1.xyz > 0.f)")
  wrapper = (SUN_WRAPPER if sun else WRAPPER).format(
      attributes=attributes,
      params=params,
      args=", ".join(names),
      normal_expr="g_SamplerGBuffer_T.SampleLevel(g_SamplerGBuffer_S_s, uv, 0).xyz" if sun else "gbuffer0.xyz",
      specular_cond=specular_cond,
      brdf_light="-g_LightParam.m_Direction.xyz" if directional else "normalize(g_LightParam.m_Position.xyz - pos)",
      sss_light="-g_LightParam.m_Direction.xyz" if directional else "g_LightParam.m_Position.xyz - pos",
      directional="true" if directional else "false")
  return header + body + "\n" + wrapper


def main() -> int:
  allow_removals = False
  folders = []
  for arg in sys.argv[1:]:
    if arg == "--allow-removals":
      allow_removals = True
    elif arg.startswith("-"):
      print(f"unknown option: {arg}", file=sys.stderr)
      print(__doc__)
      return 1
    else:
      folders.append(arg)
  if not folders:
    print(__doc__)
    return 1

  # Keep every folder's candidate per file name in input order so a later folder (e.g. asm_to_hlsl.py)
  # can recover if an earlier folder's decompile fails Generate().
  sources: dict[str, list[pathlib.Path]] = {}
  for folder in folders:
    for path in pathlib.Path(folder).glob("0x*.ps_5_0.hlsl"):
      sources.setdefault(path.name.upper(), []).append(path)

  hand_ported = {re.search(r"0x[0-9A-F]{8}", p.name).group(0) for p in GAME_DIR.glob("*_0x*.ps_5_0.hlsl")}
  hashes = []
  suns = []  # (crc, G-buffer 1 register, wrapped)
  pending_writes: dict[str, str] = {}  # file name -> HLSL source, written only if generation succeeds
  skipped = []
  for name in sorted(sources):
    crc = name.split(".")[0].upper().replace("0X", "0x")
    matched = False
    generated = False
    for path in sources[name]:
      src = path.read_text(errors="replace")
      sun = IsShadowlessSun(src) and crc not in hand_ported
      if not sun and not IsLightShader(src):
        continue
      matched = True
      out = Generate(src, sun)
      if out is None:
        continue
      if sun:
        slot = re.search(r"g_SamplerGBuffer1_T\s*:\s*register\(t(\d+)\)", FixDecompile(src)).group(1)
        if slot not in ("3", "5"):  # addon.cpp instantiates OnSunLightDraw<3u> / <5u> only
          raise SystemExit(f"{crc}: G-buffer 1 at t{slot}, add OnSunLightDraw<{slot}u> to addon.cpp")
        # Without m_DiffuseColor the variant only draws the fake specular lights (no sun light, o0 = 0):
        # nothing to wrap, only its G-buffers are captured for the point lights.
        wrapped = "m_DiffuseColor.xyz" in src.split("void main")[1]
        if wrapped:
          pending_writes[f"Sun_{crc}.ps_5_0.hlsl"] = out
        suns.append((crc, slot, wrapped))
      else:
        pending_writes[f"Light_{crc}.ps_5_0.hlsl"] = out
        hashes.append(crc)
      generated = True
      break
    if matched and not generated:
      skipped.append(crc)

  if not hashes or skipped:
    if skipped:
      print(f"aborted before writing: {len(skipped)} matched shader(s) failed Generate(): {', '.join(skipped)}",
            file=sys.stderr)
    else:
      print("aborted before writing: no light shaders matched (wrong input folder or incompatible dump format)",
            file=sys.stderr)
    return 1

  # Check whether any existing light or sun hash (including capture-only suns in point_lights.hpp)
  # or wrapper file would be dropped; abort before touching the filesystem unless --allow-removals.
  current = set(pending_writes)
  existing_lights: set[str] = set()
  existing_suns: set[str] = set()
  if HEADER.exists():
    header_text = HEADER.read_text(errors="replace")
    kshaders_match = re.search(r"kShaders\[\]\s*=\s*\{(.*?)\};", header_text, re.S)
    if kshaders_match:
      existing_lights.update(re.findall(r"\{(0x[0-9A-Fa-f]{8}),", kshaders_match.group(1)))
    ksuns_match = re.search(r"kSuns\[\]\s*=\s*\{(.*?)\};", header_text, re.S)
    if ksuns_match:
      existing_suns.update(re.findall(r"\{(0x[0-9A-Fa-f]{8}),", ksuns_match.group(1)))
  removed_files: list[str] = []
  if OUT_DIR.exists():
    for old in sorted(OUT_DIR.glob("*_0x*.ps_5_0.hlsl")):
      m = re.match(r"(Light|Sun)_(0x[0-9A-Fa-f]{8})\.ps_5_0\.hlsl$", old.name)
      if m:
        (existing_lights if m.group(1) == "Light" else existing_suns).add(m.group(2))
      if old.name not in current:
        removed_files.append(old.name)
  dropped_lights = sorted(existing_lights - set(hashes))
  dropped_suns = sorted(existing_suns - {crc for crc, _, _ in suns})
  if (dropped_lights or dropped_suns or removed_files) and not allow_removals:
    print("aborted before writing: existing entries would be removed (pass --allow-removals to accept):",
          file=sys.stderr)
    if dropped_lights:
      print(f"  dropped light hashes ({len(dropped_lights)}): {', '.join(dropped_lights)}", file=sys.stderr)
    if dropped_suns:
      print(f"  dropped sun hashes ({len(dropped_suns)}): {', '.join(dropped_suns)}", file=sys.stderr)
    if removed_files and not dropped_lights and not dropped_suns:
      print(f"  removed wrapper files ({len(removed_files)}): {', '.join(removed_files)}", file=sys.stderr)
    return 1

  OUT_DIR.mkdir(exist_ok=True)
  for filename, content in pending_writes.items():
    (OUT_DIR / filename).write_text(content)

  removed = 0
  # By file name: a variant that moved between Light_ and Sun_ leaves its old file behind otherwise.
  for old in OUT_DIR.glob("*_0x*.ps_5_0.hlsl"):
    if old.name not in current:
      old.unlink()
      removed += 1

  entries = "".join(f"    {{{h}, __{h}}},\n" for h in hashes)
  sun_entries = "".join(f"    {{{h}, {f'__{h}' if wrapped else '{}'}, {slot}u}},\n" for h, slot, wrapped in suns)
  HEADER.write_text(
      "// Generated by scripts/generate_point_lights.py: light pre-pass point/spot/plane light shaders with\n"
      f"// the diffuse BRDF and contact shadow wrapper (see point_lights/*.hlsl). {len(hashes)} variants.\n"
      "#pragma once\n\n#include <cstdint>\n#include <span>\n#include <utility>\n\n"
      "namespace point_lights {\n"
      "inline const std::pair<uint32_t, std::span<const uint8_t>> kShaders[] = {\n"
      f"{entries}}};\n\n"
      "// Sun variants without the directional shadow map: hash, code (Sun_*.hlsl, empty: fake specular only,\n"
      "// not replaced), G-buffer 1 register.\n"
      "struct SunShader {\n  uint32_t crc32;\n  std::span<const uint8_t> code;\n  uint32_t gbuffer1_slot;\n};\n"
      "inline const SunShader kSuns[] = {\n"
      f"{sun_entries}}};\n}}  // namespace point_lights\n")

  print(f"{len(hashes)} light and {sum(w for _, _, w in suns)} sun shaders generated "
        f"({len(suns)} sun variants captured), {removed} old ones removed")
  return 0


if __name__ == "__main__":
  sys.exit(main())
