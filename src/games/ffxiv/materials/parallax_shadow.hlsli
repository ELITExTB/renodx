#ifndef SRC_GAMES_FFXIV_MATERIALS_PARALLAX_SHADOW_HLSLI_
#define SRC_GAMES_FFXIV_MATERIALS_PARALLAX_SHADOW_HLSLI_
// Sun shadows inside the parallax relief travel from the materials to the sun light in G-buffer 3 .z
// (RGBA16F), next to the sky visibility (0..1) that the game keeps there. Unshadowed pixels keep the
// game's value; the 15 shadow levels are sign and integer part of values from 2 up:
//   +-(2 + (level - 1) / 2 + 0.02 + 0.96 * sky visibility)
// Everything that reads .z has to decode it: the background composite and SkyVisibility_0xADE72072.
// The values must not be filtered (Load).

#include "../shared.h"

float EncodeParallaxShadow(float sky_visibility, float shadow) {
  const uint level = (CUSTOM_PARALLAX_SHADOW > 0.f ? uint(saturate(shadow) * 15.f + 0.5f) : 0u);
  if (level == 0u) return sky_visibility;
  const float magnitude = 2.f + float((level - 1u) >> 1u) + 0.02f + 0.96f * saturate(sky_visibility);
  return ((level - 1u) & 1u) != 0u ? -magnitude : magnitude;
}

// Returns the sky visibility (.x) and the shadow (.y), both 0..1.
float2 DecodeParallaxShadow(float encoded) {
  const float magnitude = abs(encoded);
  if (magnitude < 1.5f || magnitude >= 10.f) return float2(encoded, 0.f);
  const float whole = floor(magnitude);
  const float level = (whole - 2.f) * 2.f + (encoded < 0.f ? 2.f : 1.f);
  return float2(saturate((magnitude - whole - 0.02f) / 0.96f), saturate(level / 15.f));
}

// The sky visibility at the texel that a sample at uv would hit.
float LoadSkyVisibility(Texture2D<float4> gbuffer3, float2 uv) {
  uint2 size;
  gbuffer3.GetDimensions(size.x, size.y);
  return DecodeParallaxShadow(gbuffer3.Load(int3(min(uint2(uv * size), size - 1u), 0)).z).x;
}

#endif  // SRC_GAMES_FFXIV_MATERIALS_PARALLAX_SHADOW_HLSLI_
