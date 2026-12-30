// Rain puddles: finds the ground on screen that the ground map (puddles_common) doesn't know yet. One
// thread per 4x4 pixels, a different one of them each frame.
#include "../shared.h"
#include "./puddles_common.hlsli"
#include "./puddles_surface.hlsli"

RWTexture2D<uint> u_ground : register(u0);      // only read
RWTexture2D<uint> u_candidates : register(u2);  // puddles_measure takes them over

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  const int2 size = int2(g_ScreenParameter[1].xy);
  const uint frame = uint(CUSTOM_PUDDLE_FRAME);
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
  const float from_camera_height = abs(world.y - camera.y);
  float known;
  if (DecodeGround(u_ground[texel], tile, world.y, known)
      && (abs(known) < 1.f || abs(world.y + known - camera.y) <= from_camera_height)) {
    return;
  }

  float pixel_size;
  const float3 normal = SurfaceNormal(pixel, size, view, pixel_size);
  if (normal.y < 0.8f || IsUnderside(normal, world - camera)) return;
  // Along the triangle to the cell's center.
  const float2 to_center = (float2(cell) + 0.5f) * GROUND_CELL - world.xz;
  const float height = world.y - dot(normal.xz, to_center) / normal.y;
  // Of all pixels that find the cell the smallest: the floor closest to the camera's height (steps of 2 m),
  // then the pixel closest to the center.
  const uint floor_distance = uint(min(from_camera_height * 0.5f, 62.f));
  const uint center_distance = uint(min(length(to_center) / GROUND_CELL * 64.f, 63.f));
  InterlockedMin(u_candidates[texel], EncodeCandidate(height, floor_distance, center_distance));
}
