// Rain puddles: finds the ground on screen that the ground map (puddles_common) doesn't know yet. One
// thread per 4x4 pixels, a different one of them each frame.
#include "../shared.h"
#include "./puddles_common.hlsli"
#include "./puddles_surface.hlsli"

RWTexture2D<uint> u_ground : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  const int2 size = int2(g_ScreenParameter[1].xy);
  const uint frame = uint(CUSTOM_FRAME_INDEX);
  const int2 pixel = int2(vThreadID.xy * 4u + uint2(frame & 3u, (frame >> 2u) & 3u));
  if (any(pixel >= size) || !IsBackground(pixel)) return;

  const float3 view = ViewPosition(pixel);
  const float3 world = WorldPosition(view);
  const float3 camera = float3(g_camera[3].w, g_camera[4].w, g_camera[5].w);
  const float2 from_camera = abs(world.xz - camera.xz);
  if (max(from_camera.x, from_camera.y) > (WORLD_MAP_SIZE / 2 - 2) * GROUND_CELL) return;

  const int2 cell = int2(floor(world.xz / GROUND_CELL));
  const int2 texel = WorldMapTexel(cell);
  const uint tile = GroundTile(cell);
  // Another floor (a bridge and the ground below it): the one closer to the camera's height.
  float known;
  if (DecodeGround(u_ground[texel], tile, world.y, known)
      && (abs(known) < 1.f || abs(world.y + known - camera.y) <= abs(world.y - camera.y))) {
    return;
  }

  float pixel_size;
  const float3 normal = SurfaceNormal(pixel, size, view, pixel_size);
  if (normal.y < 0.8f) return;
  // Along the triangle to the cell's center.
  const float height = world.y - dot(normal.xz, (float2(cell) + 0.5f) * GROUND_CELL - world.xz) / normal.y;
  u_ground[texel] = EncodeGround(height, 1u, tile);
}
