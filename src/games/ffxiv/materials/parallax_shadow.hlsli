#ifndef SRC_GAMES_FFXIV_MATERIALS_PARALLAX_SHADOW_HLSLI_
#define SRC_GAMES_FFXIV_MATERIALS_PARALLAX_SHADOW_HLSLI_
// What the parallax materials hand on in G-buffer 3 .z (RGBA16F), next to the sky visibility (0..1) that the
// game keeps there: the sun shadow inside the relief for the sun light, and how high the pixel lies in the
// relief for puddles and snow. Pixels with neither keep the game's value. The others are a number in all half
// floats from 2 up, the lowest bit as the sign: 16 shadows x 15 heights x 128 sky visibilities.
// Everything that reads .z has to decode it: the background composite and SkyVisibility_0xADE72072.
// The values must not be filtered (Load).

#include "../shared.h"

static const uint PARALLAX_SKY_LEVELS = 128u;
static const uint PARALLAX_HEIGHT_LEVELS = 15u;  // the middle one: level with the surroundings, or not known
static const uint PARALLAX_FIRST_HALF = 0x4000u;  // 2.0

struct ParallaxData {
  float sky_visibility;  // 0..1
  float shadow;          // 0..1
  float height;          // -1 (joint)..1, against the surroundings
};

float EncodeParallax(float sky_visibility, float shadow, float height) {
  const uint shadow_level = CUSTOM_PARALLAX_SHADOW > 0.f ? uint(saturate(shadow) * 15.f + 0.5f) : 0u;
  const uint middle = PARALLAX_HEIGHT_LEVELS / 2u;
  const uint height_level = CUSTOM_PARALLAX_HEIGHT > 0.f ? uint((clamp(height, -1.f, 1.f) + 1.f) * middle + 0.5f)
                                                         : middle;
  if (shadow_level == 0u && height_level == middle) return sky_visibility;
  const uint code = (shadow_level * PARALLAX_HEIGHT_LEVELS + height_level) * PARALLAX_SKY_LEVELS
                    + uint(saturate(sky_visibility) * (PARALLAX_SKY_LEVELS - 1u) + 0.5f);
  return f16tof32((PARALLAX_FIRST_HALF + (code >> 1u)) | ((code & 1u) << 15u));
}

ParallaxData DecodeParallax(float encoded) {
  ParallaxData data;
  data.sky_visibility = encoded;
  data.shadow = 0.f;
  data.height = 0.f;
  if (abs(encoded) >= 2.f) {
    const uint bits = f32tof16(encoded);
    const uint code = (((bits & 0x7FFFu) - PARALLAX_FIRST_HALF) << 1u) | (bits >> 15u);
    const uint relief = code / PARALLAX_SKY_LEVELS;
    data.sky_visibility = float(code % PARALLAX_SKY_LEVELS) / (PARALLAX_SKY_LEVELS - 1u);
    data.shadow = saturate(float(relief / PARALLAX_HEIGHT_LEVELS) / 15.f);
    data.height = float(relief % PARALLAX_HEIGHT_LEVELS) / (PARALLAX_HEIGHT_LEVELS / 2u) - 1.f;
  }
  return data;
}

// The sky visibility at the texel that a sample at uv would hit.
float LoadSkyVisibility(Texture2D<float4> gbuffer3, float2 uv) {
  uint2 size;
  gbuffer3.GetDimensions(size.x, size.y);
  return DecodeParallax(gbuffer3.Load(int3(min(uint2(uv * size), size - 1u), 0)).z).sky_visibility;
}

#endif  // SRC_GAMES_FFXIV_MATERIALS_PARALLAX_SHADOW_HLSLI_
