#ifndef SRC_GAMES_FFXIV_LIGHT_SHAFTS_COMMON_HLSLI_
#define SRC_GAMES_FFXIV_LIGHT_SHAFTS_COMMON_HLSLI_

// Light shafts (light_shafts.hpp): what both passes read, the constants of the game's fog draw and the copied ones.

cbuffer cFogParam : register(b1) {
  float4 cFogParam[8] : packoffset(c0);  // [4].xyz camera, [5].xy view distance from depth
}

cbuffer cExpHeightFogParam : register(b2) {
  float4 cExpHeightFogParam[3] : packoffset(c0);
}

cbuffer cC2W : register(b3) {
  row_major float4x4 cC2W : packoffset(c0);
}

// light_shafts.hpp, Constant
#define SHAFT_INVERSE_VIEW    0u  // three rows
#define SHAFT_LIGHT_DIRECTION 3u  // view space, towards the sun or moon
#define SHAFT_LIGHT_COLOR     4u
#define SHAFT_SCENE_SCALE     5u  // .x: the scene holds sqrt(color) * scale
#define SHAFT_VOLUME          6u  // .w: 1 / reach of the game's volume in meters

// The game's volume starts here, its slices lie at the squares of their number.
#define SHAFT_START 0.5f

float ShaftViewDistance(float depth) { return 1.f / max(cFogParam[5].y * depth + cFogParam[5].x, 1e-6f); }

// From the camera through a point of the picture, in world space, as long as one meter of view distance.
float3 ShaftRay(float2 uv) {
  const float depth = max(cFogParam[5].w, 1e-3f);
  const float4 position = mul(cC2W, float4(uv * float2(2.f, -2.f) + float2(-1.f, 1.f), depth, 1.f));
  return (position.xyz / position.w - cFogParam[4].xyz) / ShaftViewDistance(depth);
}

#endif  // SRC_GAMES_FFXIV_LIGHT_SHAFTS_COMMON_HLSLI_
