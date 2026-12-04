#ifndef SRC_GAMES_FFXIVBENCHMARK_AO_FULL_COMMON_HLSLI_
#define SRC_GAMES_FFXIVBENCHMARK_AO_FULL_COMMON_HLSLI_

// Full resolution AO. The mod's own compute passes, dispatched from the addon right after the
// game's AO passes while their constant buffers and samplers are still bound:
//   b0/b1  the game's constants of the pass we run behind (see each shader; the benchmark binds
//          the AO constants at b0 in every AO pass and no camera constants)
//   b13    shader_injection (pushed by the addon)
//   t20+   full resolution game inputs and the mod's own textures (pushed by the addon)
//   u0/u1  the mod's own outputs

#include "./shared.h"

static const float AO_PI = 3.14159265f;
static const float AO_PI_HALF = 1.57079633f;

// The AO's effect radius (view space meters) at linear depth z, from the game's AO constants
// (cConstant0[0] of the AO main pass) and the Radius setting. Shared by GT-VBAO and CORTAO.
float AoEffectRadius(float4 c0, float z) {
  return c0.x * lerp(0.25f, c0.y, saturate(0.5f * (z - 0.5f))) * CUSTOM_AO_RADIUS;
}

// XeGTAO packed edges (2 bits per direction: L R T B).
float4 UnpackEdges(float packed) {
  uint value = (uint)(packed * 255.5f);
  return float4((value >> 6) & 3u, (value >> 4) & 3u, (value >> 2) & 3u, value & 3u) / 3.f;
}

float PackEdges(float4 edges) {
  edges = round(saturate(edges) * 2.9f);
  return dot(edges, float4(64.f / 255.f, 16.f / 255.f, 4.f / 255.f, 1.f / 255.f));
}

uint2 TextureSize(Texture2D<float4> tex) {
  uint2 size;
  tex.GetDimensions(size.x, size.y);
  return size;
}

uint2 TextureSize(Texture2D<float> tex) {
  uint2 size;
  tex.GetDimensions(size.x, size.y);
  return size;
}

#endif  // SRC_GAMES_FFXIVBENCHMARK_AO_FULL_COMMON_HLSLI_
