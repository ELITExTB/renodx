// Rain puddles: the height of the game's water in a map fixed in the world (puddles_common). The puddle
// pass runs long before the water is drawn and sees the ground below it: puddles there would shine
// through the surface. Dispatched behind the depth copy that follows the water, for the next frames, with
// the camera (b0) and screen size (b1) of the velocity pass. One thread per 2x2 pixels, a different one
// of them each frame.
#include "../shared.h"
#include "./puddles_common.hlsli"
#include "./puddles_surface.hlsli"

// t0 (g_DepthT): the scene with the water.
Texture2D<float4> g_SceneDepthT : register(t21);  // without it
RWTexture2D<uint> u_water : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  const int2 size = int2(g_ScreenParameter[1].xy);
  const uint frame = uint(CUSTOM_FRAME_INDEX);
  const int2 pixel = int2(vThreadID.xy * 2u + uint2(frame & 1u, (frame >> 1u) & 1u));
  // Reversed depth: water where it is closer than the scene.
  if (any(pixel >= size)
      || g_DepthT.Load(int3(pixel, 0)).x <= g_SceneDepthT.Load(int3(pixel, 0)).x * 1.0001f) {
    return;
  }

  const float3 view = ViewPosition(pixel);
  const float3 world = WorldPosition(view);
  const float2 from_camera = abs(world.xz - float2(g_camera[3].w, g_camera[5].w));
  if (max(from_camera.x, from_camera.y) > (WORLD_MAP_SIZE / 2 - 2) * WATER_CELL) return;

  float pixel_size;
  if (SurfaceNormal(pixel, size, view, pixel_size).y < 0.8f) return;  // waterfalls

  const int2 cell = int2(floor(world.xz / WATER_CELL));
  const int2 texel = WorldMapTexel(cell);
  const uint tile = GroundTile(cell);
  // Slowly between the waves; another water (a pool above another) at once.
  float known;
  const float height = (DecodeGround(u_water[texel], tile, world.y, known) && abs(known) < 1.f) ? known * 0.875f : 0.f;
  u_water[texel] = EncodeGround(world.y + height, 1u, tile);
}
