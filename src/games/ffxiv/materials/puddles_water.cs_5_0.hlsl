// Rain puddles: the height of the game's water in a map fixed in the world (puddles_common). The puddle
// pass runs long before the water is drawn and sees the ground below it: puddles there would shine
// through the surface. Dispatched behind the depth copy that follows the water, for the next frames, with
// the addon's copy of the velocity pass' camera and screen size (b0). One thread per 2x2 pixels, a different one
// of them each frame.
#include "../shared.h"
#include "./puddles_common.hlsli"
#define SCENE_CONSTANTS_REGISTER b0
#include "./puddles_surface.hlsli"

// t0 (g_DepthT): the scene with the water.
Texture2D<float4> g_SceneDepthT : register(t21);  // without it
RWTexture2D<uint> u_water : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  const int2 size = int2(g_ScreenParameter[1].xy);
  const uint frame = uint(CUSTOM_PUDDLE_FRAME);
  const int2 pixel = int2(vThreadID.xy * 2u + uint2(frame & 1u, (frame >> 1u) & 1u));
  // Reversed depth: water where it is closer than the scene.
  if (any(pixel >= size)
      || g_DepthT.Load(int3(pixel, 0)).x <= g_SceneDepthT.Load(int3(pixel, 0)).x * 1.0001f) {
    return;
  }

  const float3 view = ViewPosition(pixel);
  const float3 world = WorldPosition(view);
  const float3 camera = float3(g_camera[3].w, g_camera[4].w, g_camera[5].w);
  const float2 from_camera = abs(world.xz - camera.xz);
  if (max(from_camera.x, from_camera.y) > (WORLD_MAP_SIZE / 2 - 2) * WATER_CELL) return;

  float pixel_size;
  if (SurfaceNormal(pixel, size, view, pixel_size).y < 0.8f) return;  // waterfalls

  const int2 cell = int2(floor(world.xz / WATER_CELL));
  const int2 texel = WorldMapTexel(cell);
  const uint tile = GroundTile(cell);
  // Once per cell and frame (the count bits hold the frame; a cell last seen exactly 15 frames ago waits one
  // frame more), slowly between the waves. Of two waters above each other the one closer to the camera's
  // height.
  const uint stamp = frame % (GROUND_MAX_COUNT + 1u);
  uint encoded = u_water[texel];
  [loop]
  for (uint i = 0u; i < 4u; ++i) {
    float height = 0.f;  // above the pixel
    float known;
    if (DecodeGround(encoded, tile, world.y, known)) {
      if (abs(known) < 1.f) {
        if ((encoded >> 28u) == stamp) return;
        height = known * pow(0.875f, CUSTOM_PUDDLE_SECONDS * 60.f);
      } else if (abs(world.y + known - camera.y) <= abs(world.y - camera.y)) {
        return;
      }
    }
    uint seen;
    InterlockedCompareExchange(u_water[texel], encoded, EncodeGround(world.y + height, stamp, tile), seen);
    if (seen == encoded) return;
    encoded = seen;
  }
}
