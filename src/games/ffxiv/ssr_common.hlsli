#ifndef SRC_GAMES_FFXIV_SSR_COMMON_HLSLI_
#define SRC_GAMES_FFXIV_SSR_COMMON_HLSLI_

// Screen space reflections (ssr.hpp): the passes run right before the game's background composite
// with its constant buffers at b0/b1 (camera helpers of the GI, gi_common.hlsli).
#include "./gi_common.hlsli"

static const uint SSR_MIPS = 6u;  // ao_full::kPyramidMips

// The composite's roughness (0 = mirror): G-buffer 1 .y, pulled towards 0.2 by wetness (.w).
float SsrRoughness(float4 gbuffer1) {
  return lerp(gbuffer1.y, 0.2f, saturate((gbuffer1.w - 0.2f) * 1.25f));
}

#endif  // SRC_GAMES_FFXIV_SSR_COMMON_HLSLI_
