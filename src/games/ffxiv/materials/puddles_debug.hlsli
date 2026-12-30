#ifndef SRC_GAMES_FFXIV_PUDDLES_DEBUG_HLSLI_
#define SRC_GAMES_FFXIV_PUDDLES_DEBUG_HLSLI_
#include "../shared.h"

Texture2D<float4> g_ModPuddleMaskT : register(t12);  // puddles_mask or snow_mask, bound by the addon for the debug view

// The rain puddles' and the snow's Debug View; false: off or no mask this frame.
bool PuddleDebugView(float2 position, uint2 screen_size, out float3 color) {
  color = 0.f;
  if (CUSTOM_PUDDLE_DEBUG == 0.f) return false;
  uint2 mask_size;
  g_ModPuddleMaskT.GetDimensions(mask_size.x, mask_size.y);
  if (mask_size.x == 0u) return false;
  const float4 mask = g_ModPuddleMaskT.Load(int3(position * float2(mask_size) / float2(screen_size), 0));
  if (CUSTOM_PUDDLE_DEBUG == 2.f) {
    color = mask.x;
  } else if (CUSTOM_PUDDLE_DEBUG == 3.f) {
    // .y takes the wetness of puddles and covered ground away together.
    color = mask.x < 1.f ? 1.f - (1.f - mask.y) / (1.f - mask.x) : 0.f;
  } else if (CUSTOM_PUDDLE_DEBUG == 4.f) {
    color = mask.xyz;  // snow_mask
  } else if (mask.w > 0.8f) {
    color = float3(1.f, 0.f, 0.f);
  } else if (mask.w > 0.5f) {
    color = float3(1.f, 1.f, 0.f);
  } else if (mask.w > 0.2f) {
    color = float3(0.f, 1.f, 0.f);
  } else if (mask.w > 0.f) {
    color = float3(0.f, 0.f, 1.f);
  }
  return true;
}

#endif  // SRC_GAMES_FFXIV_PUDDLES_DEBUG_HLSLI_
