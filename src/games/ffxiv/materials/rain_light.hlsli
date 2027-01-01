#ifndef SRC_GAMES_FFXIV_RAIN_LIGHT_HLSLI_
#define SRC_GAMES_FFXIV_RAIN_LIGHT_HLSLI_

// The lamps' light in front of the camera (rain_light.hpp): a grid over the picture, its slices closer together
// near the camera.
static const float RAIN_LIGHT_NEAR = 0.5f;  // meters
static const float RAIN_LIGHT_FAR = 100.f;

// 0..1 over the grid's depth.
float RainLightSlice(float depth) {
  return log(depth / RAIN_LIGHT_NEAR) / log(RAIN_LIGHT_FAR / RAIN_LIGHT_NEAR);
}

float RainLightDepth(float slice) {
  return RAIN_LIGHT_NEAR * pow(RAIN_LIGHT_FAR / RAIN_LIGHT_NEAR, slice);
}

#endif  // SRC_GAMES_FFXIV_RAIN_LIGHT_HLSLI_
