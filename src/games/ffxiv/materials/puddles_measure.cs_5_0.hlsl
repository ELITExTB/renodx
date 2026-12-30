// Rain puddles: takes the cells puddles_ground found into the ground map (puddles_common) and measures the
// known ones where they are on screen, each at its center, averaged over many frames.
#include "../shared.h"
#include "./puddles_common.hlsli"
#include "./puddles_surface.hlsli"

RWTexture2D<uint> u_ground : register(u0);
RWTexture2D<uint> u_flatness : register(u1);  // only cleared: the flatness of another floor
RWTexture2D<uint> u_candidates : register(u2);

// Height of the ground at the cell's center from the pixel that shows it; false: hidden or out of view.
// Relative to the camera, height in: what is known.
bool MeasureGround(float2 center, float3 camera, int2 size, inout float height) {
  // The pixel is found with the known height, then with the one measured there: seen from the side, a
  // small error of the height is a large one on the ground.
  bool visible = true;
  [unroll]
  for (uint i = 0u; i < 4u; ++i) {
    const float3 from_camera = float3(center.x - camera.x, height, center.y - camera.z);
    const float4 view = float4(from_camera.x * g_camera[3].xyz + from_camera.y * g_camera[4].xyz
                               + from_camera.z * g_camera[5].xyz, 1.f);
    const float2 clip = float2(dot(g_camera[18], view), dot(g_camera[19], view));
    const float w = dot(g_camera[21], view);
    visible = visible && all(abs(clip) < w);
    [branch]
    if (visible) {
      const int2 pixel = min(int2((clip / w * float2(0.5f, -0.5f) + 0.5f) * float2(size)), size - 1);
      const float3 surface = ViewPosition(pixel);
      float pixel_size;
      const float3 normal = SurfaceNormal(pixel, size, surface, pixel_size);
      const float3 world = WorldPosition(surface);
      const float2 to_center = center - world.xz;
      const float previous = height;
      height = world.y - camera.y - dot(normal.xz, to_center) / max(normal.y, 0.8f);
      // The last one has to confirm the height, and not see something in front of the center instead: a
      // cell half behind a rise would swing between two heights.
      visible = IsBackground(pixel) && normal.y >= 0.8f && !IsUnderside(normal, world - camera)
                && (i < 3u ? length(to_center) < 2.f
                           : length(to_center) < 0.5f * GROUND_CELL + pixel_size && abs(height - previous) < 0.02f);
    }
  }
  return visible;
}

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  const float3 camera = float3(g_camera[3].w, g_camera[4].w, g_camera[5].w);
  const int2 texel = int2(vThreadID.xy);
  const int2 cell = WorldMapCell(texel, camera.xz, GROUND_CELL);
  const uint tile = GroundTile(cell);

  uint encoded = u_ground[texel];
  const uint candidate = u_candidates[texel];
  if (candidate != GROUND_EMPTY) {
    encoded = GroundFromCandidate(candidate, tile);
    u_ground[texel] = encoded;
    u_candidates[texel] = GROUND_EMPTY;
    u_flatness[texel] = 0u;
  }
  float known;  // relative to the camera
  if (!DecodeGround(encoded, tile, camera.y, known)) return;

  float height = known;
  if (MeasureGround((float2(cell) + 0.5f) * GROUND_CELL, camera, int2(g_ScreenParameter[1].xy), height)) {
    uint count = encoded >> 28u;
    const float change = height - known;
    if (change > 0.1f && count > 1u) {
      // Something on the ground (grass): only if it stays.
      height = known;
      --count;
    } else if (abs(change) > 0.1f) {
      count = 1u;
      if (abs(change) > 1.f) u_flatness[texel] = 0u;
    } else {
      height = known + change / (count < GROUND_MAX_COUNT ? count + 1.f : 32.f);
      count = min(count + 1u, GROUND_MAX_COUNT);
    }
    u_ground[texel] = EncodeGround(camera.y + height, count, tile);
  }
}
