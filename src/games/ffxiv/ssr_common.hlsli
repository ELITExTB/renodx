#ifndef SRC_GAMES_FFXIV_SSR_COMMON_HLSLI_
#define SRC_GAMES_FFXIV_SSR_COMMON_HLSLI_

// Screen space reflections (ssr.hpp): the passes run right before the game's background composite
// with its constant buffers at b0/b1 (camera helpers of the GI, gi_common.hlsli).
#include "./gi_common.hlsli"

static const uint SSR_MIPS = 6u;  // ao_full::kPyramidMips

// View depth (clip w) of a view space position.
float SsrDepth(float3 view_position) {
  return dot(gi_camera[GI_PROJECTION + 3u], float4(view_position, 1.f));
}

// Hi-Z pyramid (ssr_hiz_build / ssr_hiz_downsample): level L (1..SSR_HIZ_LEVELS, mip L - 1 of the
// texture) holds per cell of 2^L x 2^L pixels x = the closest surface's 1 / depth (max), y = the
// farthest surface's 1 / depth (min); sky counts in neither (EMPTY). Level 0 is the view position
// texture itself. Odd sizes: the last column / row of a level also takes the source's third
// texel, so every pixel is covered by the cell min(pixel >> L, size_L - 1) (conservative).
static const uint SSR_HIZ_LEVELS = 6u;  // ao_full::kPyramidMips
static const float2 SSR_HIZ_EMPTY = float2(0.f, 3.0e38f);

float2 SsrHizMerge(float2 a, float2 b) {
  return float2(max(a.x, b.x), min(a.y, b.y));
}

float2 SsrHizTexel(float3 view_position) {
  if (!GiIsSurface(view_position)) return SSR_HIZ_EMPTY;
  const float k = 1.f / max(SsrDepth(view_position), 1e-4f);
  return float2(k, k);
}

// Last source texel (inclusive) a destination texel takes: 2 t + 1, at the last texel the rest of
// the source (2 t + 2 at odd sizes).
uint2 SsrHizLast(uint2 texel, uint2 size, uint2 source_size) {
  const uint2 last = texel * 2u + 1u;
  return min(uint2(texel.x + 1u == size.x ? source_size.x - 1u : last.x,
                   texel.y + 1u == size.y ? source_size.y - 1u : last.y),
             source_size - 1u);
}

// The composite's roughness (0 = mirror): G-buffer 1 .y, pulled towards 0.2 by wetness (.w).
float SsrRoughness(float4 gbuffer1) {
  return lerp(gbuffer1.y, 0.2f, saturate((gbuffer1.w - 0.2f) * 1.25f));
}

// Reprojection check: how far last frame's view position at the reprojected pixel lies from where
// this frame's surface was last frame (both in last frame's view space), relative to a tolerance
// (> 1: another surface was there, e.g. the wall behind a thin branch, or the sky).
float SsrReprojectionError(float3 previous_position, float3 expected) {
  if (!GiIsSurface(previous_position)) return 2.f;
  const float expected_distance = length(expected);
  return abs(length(previous_position) - expected_distance) / (0.05f + 0.02f * expected_distance);
}

#endif  // SRC_GAMES_FFXIV_SSR_COMMON_HLSLI_
