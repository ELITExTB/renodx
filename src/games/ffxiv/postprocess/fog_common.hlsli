#ifndef SRC_GAMES_FFXIV_FOG_COMMON_HLSLI_
#define SRC_GAMES_FFXIV_FOG_COMMON_HLSLI_

// The game's fullscreen fog (Fog_0x57A9C406, Fog_0xDB1A07BF): after the opaque geometry, before
// water, glass and VFX (those fog themselves, ~2100 variants with g_FogParameter, not covered).
// It outputs the fog color (unpremultiplied) and its opacity; the blend puts it over the scene
// target as scene * (1 - a) + color * a. The scene target holds sqrt encoded color (the
// background composite writes sqrt(color) * m_Misc2.x), so the game's fog mixes in that space.
//
// Fog Strength scales the opacity. Fog Hue Preservation needs the scene behind the fog: the addon
// copies the scene target before the draw (fog.hpp, t20). The wanted result R is built in OKLab
// from the vanilla result (lightness) and the surface behind it (hue, up to 20 % of the saturation), and
// the color output is solved so that the unchanged blend gives exactly R:
//   color' = (R - scene * (1 - a)) / a.
// The opacity (and with it the alpha channel the blend writes) stays the vanilla one, times the
// strength. Sky pixels keep the vanilla fog.

#include "../shared.h"

Texture2D<float4> g_SceneBeforeFogT : register(t20);  // mod: copy of the scene target, or unbound

float3 FogDecode(float3 encoded) { return sign(encoded) * encoded * encoded; }
float3 FogEncode(float3 linear_color) { return sign(linear_color) * sqrt(abs(linear_color)); }

float4 ApplyFogSettings(float3 color, float alpha, float4 position, bool sky) {
  alpha *= CUSTOM_FOG_STRENGTH;
  if (CUSTOM_FOG_HUE <= 0.f || sky || alpha <= 1e-3f) return float4(color, alpha);

  uint2 size;
  g_SceneBeforeFogT.GetDimensions(size.x, size.y);
  if (size.x == 0u) return float4(color, alpha);  // copy failed: vanilla color
  const float3 scene = g_SceneBeforeFogT.Load(int3(int2(position.xy), 0)).rgb;

  const float3 vanilla = scene * (1.f - alpha) + color * alpha;  // what the blend would write
  const float3 vanilla_lab = renodx::color::oklab::from::BT709(FogDecode(vanilla));
  const float3 scene_lab = renodx::color::oklab::from::BT709(FogDecode(scene));

  // Hue of the surface (all of it at 100 %), saturation only up to 20 % of the way back to the
  // clear surface: the fog's lightness stays, and the clear chroma at that lightness reads as neon
  // (Tom's test: half the chroma back at 100 % turned pink flowers "radioactive"). Grey surfaces
  // (no hue of their own) keep the fog's tint.
  const float vanilla_chroma = length(vanilla_lab.yz);
  const float scene_chroma = length(scene_lab.yz);
  const float target_chroma = lerp(vanilla_chroma, scene_chroma, 0.2f * CUSTOM_FOG_HUE);
  const float hue_weight = saturate(scene_chroma / 0.02f);
  const float2 scene_ab = scene_lab.yz * (target_chroma / max(scene_chroma, 1e-6f));
  const float2 ab = lerp(vanilla_lab.yz, scene_ab, CUSTOM_FOG_HUE * hue_weight);

  // Kept inside BT.709 (no negative channels from the chroma at the fog's lightness).
  const float3 result = FogEncode(max(renodx::color::bt709::from::OkLab(float3(vanilla_lab.x, ab)), 0.f));
  return float4((result - scene * (1.f - alpha)) / alpha, alpha);
}

#endif  // SRC_GAMES_FFXIV_FOG_COMMON_HLSLI_
