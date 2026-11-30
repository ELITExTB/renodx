#ifndef SRC_GAMES_FFXIV_SKY_OCCLUSION_COMMON_HLSLI_
#define SRC_GAMES_FFXIV_SKY_OCCLUSION_COMMON_HLSLI_

#include "./shared.h"

// Top down height map of the sun shadow casters (sky_occlusion.hpp keeps the same size).
static const float SKY_HEIGHT_MAP_SIZE = 1024.f;
// g_CameraParameter is 59 registers (944 bytes); c59 holds the height map parameters.
static const uint SKY_CAMERA_REGISTERS = 60u;
// Vertical range of the height map around the camera, in meters.
static const float SKY_HEIGHT_ABOVE = 100.f;
static const float SKY_HEIGHT_BELOW = 100.f;

// The map covers the search range plus a margin around the camera.
float SkyHalfExtent() {
  return CUSTOM_SKY_OCCLUSION_RANGE + 8.f;
}

#endif  // SRC_GAMES_FFXIV_SKY_OCCLUSION_COMMON_HLSLI_
