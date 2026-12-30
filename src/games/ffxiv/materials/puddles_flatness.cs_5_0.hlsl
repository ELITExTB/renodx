// Rain puddles: how level the ground is, in a map fixed in the world (puddles_common). Measured around each
// pixel on screen, it would depend on the view and on the characters standing in front of the ground.
// Measures the known cells of the ground map where they are on screen, each at its center, averaged over
// many frames. The flatness follows slowly: whatever comes into view, the puddles fade and don't jump.
#include "../shared.h"
#include "./puddles_common.hlsli"
#include "./puddles_surface.hlsli"

RWTexture2D<uint> u_ground : register(u0);
RWTexture2D<uint> u_flatness : register(u1);

static const float FADE = 0.5f;  // per second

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
      visible = IsBackground(pixel) && normal.y >= 0.8f
                && (i < 3u ? length(to_center) < 2.f
                           : length(to_center) < 0.5f * GROUND_CELL + pixel_size && abs(height - previous) < 0.02f);
    }
  }
  return visible;
}

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  // The cell of this texel around the camera.
  const float3 camera = float3(g_camera[3].w, g_camera[4].w, g_camera[5].w);
  const int2 texel = int2(vThreadID.xy);
  const int2 first = int2(floor(camera.xz / GROUND_CELL)) - WORLD_MAP_SIZE / 2;
  const int2 cell = first + ((texel - first) & (WORLD_MAP_SIZE - 1));
  const uint tile = GroundTile(cell);

  const uint encoded = u_ground[texel];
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
    } else {
      height = known + change / (count < GROUND_MAX_COUNT ? count + 1.f : 32.f);
      count = min(count + 1u, GROUND_MAX_COUNT);
    }
    u_ground[texel] = EncodeGround(camera.y + height, count, tile);
  } else {
    height = known;
  }

  // The plane that fits the 5x5 cells around it, by least squares. Sums of 1, x, z, height; xx, zz, xz;
  // height * x, height * z (in cells).
  static const float WEIGHTS[5] = {1.f, 4.f, 6.f, 4.f, 1.f};
  float4 sums = 0.f;
  float3 squares = 0.f;
  float2 heights = 0.f;
  [unroll]
  for (int z = -2; z <= 2; ++z) {
    [unroll]
    for (int x = -2; x <= 2; ++x) {
      const int2 other = cell + int2(x, z);
      float other_height;
      if (!DecodeGround(u_ground[WorldMapTexel(other)], GroundTile(other), camera.y + height, other_height)) continue;
      // Without what isn't this ground: things standing on it, other floors.
      const float weight = WEIGHTS[x + 2] * WEIGHTS[z + 2] / 256.f * saturate(2.5f - 5.f * abs(other_height));
      const float2 offset = float2(x, z);
      sums += weight * float4(1.f, offset, other_height);
      squares += weight * float3(offset * offset, offset.x * offset.y);
      heights += weight * other_height * offset;
    }
  }
  if (sums.x < 0.4f) return;  // not enough around it yet
  // Level as far as nothing is known.
  static const float PRIOR = 0.02f;
  squares += float3(PRIOR, PRIOR, 0.f) - float3(sums.yz * sums.yz, sums.y * sums.z) / sums.x;
  heights -= sums.w * sums.yz / sums.x;
  const float target = SlopeFlatness(float2(squares.y * heights.x - squares.z * heights.y,
                                            squares.x * heights.y - squares.z * heights.x)
                                     / ((squares.x * squares.y - squares.z * squares.z) * GROUND_CELL));

  float flatness;
  const float step = FADE * min(CUSTOM_FRAME_TIME_MS * 0.001f, 0.1f);
  u_flatness[texel] = EncodeFlatness(DecodeFlatness(u_flatness[texel], tile, flatness)
                                         ? clamp(target, flatness - step, flatness + step)
                                         : target,
                                     tile);
}
