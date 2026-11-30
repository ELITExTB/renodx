#ifndef SRC_GAMES_FFXIV_SKY_OCCLUSION_COMMON_HLSLI_
#define SRC_GAMES_FFXIV_SKY_OCCLUSION_COMMON_HLSLI_

#include "./shared.h"

// Top down height map of the sun shadow casters (sky_occlusion.hpp keeps the same sizes).
static const float SKY_HEIGHT_MAP_SIZE = 2048.f;
static const uint SKY_HEIGHT_MAP_MIPS = 6u;
static const uint SKY_MAX_CASCADES = 8u;

// Sky data (Buffer<float4>, written by sky_occlusion_build):
//   [0-3]          rows of main view -> height map clip
//   [4]            x half extent (m), y vertical range (m)
//   [8 + 4c .. +3] rows of cascade c clip -> height map clip
// Height map clip: x, y over the map (v grows with world z), z = (top - height) / range.
static const uint SKY_DATA_MAIN_VIEW = 0u;
static const uint SKY_DATA_PARAMS = 4u;
static const uint SKY_DATA_CASCADES = 8u;

// The map covers the search range plus a margin around the camera.
float SkyHalfExtent() {
  return CUSTOM_SKY_OCCLUSION_RANGE + 8.f;
}

// Height covered above and below the camera, in meters: at least 100, and as much as the search
// range, so valleys and cliffs within reach are still in the map.
float SkyHeightHalfRange() {
  return max(100.f, SkyHalfExtent());
}

float4x4 LoadSkyMatrix(Buffer<float4> data, uint first) {
  return float4x4(data[first], data[first + 1u], data[first + 2u], data[first + 3u]);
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

#endif  // SRC_GAMES_FFXIV_SKY_OCCLUSION_COMMON_HLSLI_
