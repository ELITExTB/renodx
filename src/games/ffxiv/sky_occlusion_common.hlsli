#ifndef SRC_GAMES_FFXIV_SKY_OCCLUSION_COMMON_HLSLI_
#define SRC_GAMES_FFXIV_SKY_OCCLUSION_COMMON_HLSLI_

#include "./shared.h"

// Top down height map of the sun shadow casters (sky_occlusion.hpp keeps the same size).
static const float SKY_HEIGHT_MAP_SIZE = 2048.f;
// g_CameraParameter is 59 registers (944 bytes); c59 holds the height map parameters.
static const uint SKY_CAMERA_REGISTERS = 60u;
// The map covers the search range plus a margin around the camera.
float SkyHalfExtent() {
  return CUSTOM_SKY_OCCLUSION_RANGE + 8.f;
}

// Height covered above and below the camera, in meters: at least 100, and as much as the search
// range, so valleys and cliffs within reach are still in the map.
float SkyHeightHalfRange() {
  return max(100.f, SkyHalfExtent());
}

#endif  // SRC_GAMES_FFXIV_SKY_OCCLUSION_COMMON_HLSLI_
