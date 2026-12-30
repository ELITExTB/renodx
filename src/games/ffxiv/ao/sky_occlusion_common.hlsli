#ifndef SRC_GAMES_FFXIV_SKY_OCCLUSION_COMMON_HLSLI_
#define SRC_GAMES_FFXIV_SKY_OCCLUSION_COMMON_HLSLI_

#include "../shared.h"

// Two top down height maps of the sun shadow casters, both centered on the camera: a fine one for
// the near steps of the horizon search and a coarse one covering the whole range (sky_occlusion.hpp
// keeps the same sizes).
static const float SKY_HEIGHT_MAP_SIZE = 2048.f;
static const uint SKY_HEIGHT_MAP_MIPS = 6u;
static const float SKY_NEAR_HALF_EXTENT = 128.f;  // meters, 12.5 cm texels
static const uint SKY_MAX_CASCADES = 8u;

// Sky space: meters relative to the camera, x = world x, y = -world z (v of the maps grows with
// world z), z = (top - height) / vertical range, so 0 is the top of the range and 1 its bottom.
//
// Sky data (Buffer<float4>, written by sky_occlusion_build):
//   [0-3]          rows of main view -> sky space
//   [4], [5]       near, far map: xy center (sky space), z half extent (m)
//   [6]            x vertical range (m), yzw the camera's world position (puddles_cover, a frame later)
//   [8 + 4c .. +3] rows of cascade c clip -> sky space (all zero: cascade not captured)
static const uint SKY_DATA_MAIN_VIEW = 0u;
static const uint SKY_DATA_NEAR_MAP = 4u;
static const uint SKY_DATA_FAR_MAP = 5u;
static const uint SKY_DATA_PARAMS = 6u;
static const uint SKY_DATA_CASCADES = 8u;

// The far map covers the search range plus a margin around the camera, and at least the near map
// (it decides which pixels get sky occlusion at all).
float SkyFarHalfExtent() {
  return max(SKY_NEAR_HALF_EXTENT, CUSTOM_SKY_OCCLUSION_RANGE + 8.f);
}

// Height covered above and below the camera, in meters: at least 100, and as much as the search
// range, so valleys and cliffs within reach are still in the maps.
float SkyHeightHalfRange() {
  return max(100.f, SkyFarHalfExtent());
}

float4x4 LoadSkyMatrix(Buffer<float4> data, uint first) {
  return float4x4(data[first], data[first + 1u], data[first + 2u], data[first + 3u]);
}

// Sky space xy -> uv of a map (xy center, z half extent).
float2 SkyMapUv(float2 sky_xy, float4 map) {
  const float2 clip = (sky_xy - map.xy) / map.z;
  return float2(0.5f + 0.5f * clip.x, 0.5f - 0.5f * clip.y);
}

bool InsideSkyMap(float2 uv) {
  return all(uv >= 0.f) && all(uv < 1.f);
}

// Height map texels: 0 = no caster, otherwise 1 + the height above the bottom of the range in
// 24 bit steps, so InterlockedMax keeps the highest caster.
static const float SKY_HEIGHT_STEPS = 16777215.f;

uint EncodeSkyHeight(float height_from_bottom) {
  return (uint)(saturate(height_from_bottom) * SKY_HEIGHT_STEPS) + 1u;
}

float DecodeSkyHeight(uint value) {
  return (float)(value - 1u) / SKY_HEIGHT_STEPS;
}

// Horizons for CORTAO (sky_occlusion_horizons): per half res texel the sine of the highest
// occluder's elevation in 8 directions, 8 bits each (directions 0-3 in x, 4-7 in y). Direction k
// points at sky space angle (k + SkyAzimuthOffset) * 45 degrees; the offset changes per texel and
// frame, so pillars between two directions leave no fixed star pattern.
static const uint SKY_HORIZON_DIRECTIONS = 8u;

float SkyAzimuthOffset(uint2 half_pixel) {
  return frac(52.9829189f * frac(dot(float2(half_pixel) + 5.588238f * CUSTOM_FRAME_INDEX,
                                     float2(0.06711056f, 0.00583715f))));
}

float SkyHorizon(uint2 packed, uint direction) {
  return float(((direction < 4u ? packed.x : packed.y) >> ((direction & 3u) * 8u)) & 255u) / 255.f;
}

// Fades the sky occlusion out over the outer 15% of the far map: no hard square edge in the
// distance (the search there also runs out of the map).
float SkyEdgeFade(float2 far_uv) {
  const float2 edge = abs(far_uv * 2.f - 1.f);
  return saturate((1.f - max(edge.x, edge.y)) / 0.15f);
}

#endif  // SRC_GAMES_FFXIV_SKY_OCCLUSION_COMMON_HLSLI_
