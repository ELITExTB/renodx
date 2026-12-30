// Snow cover: roofs as in puddles_cover, but all but fixed once they were in view. The height map meets a leaf of a
// crown in one frame and a gap in the next, and may miss whole trees for a while when the camera turns:
// puddles_cover follows that, and the snow below changed its shape. Snow that lies must not vanish again.
// With its own tiles: the gaps it closes are unknown to puddles_cover.
#include "./puddles_camera.hlsli"
#include "./puddles_height_map.hlsli"

RWTexture2D<float> u_height : register(u0);
RWTexture2D<float> u_seen : register(u1);  // seconds the cell was in view while snow lay
RWTexture2D<uint> u_tile : register(u2);

static const float SETTLE_SECONDS = 1.f;
static const float SETTLE_RISE = 20.f;  // meters per second: what only passes (a flying mount) doesn't reach a roof
static const float RISE = 0.1f;
static const float SINK = 0.02f;
static const float SEEN_DISTANCE = 60.f;  // meters, farther roofs may still be too coarse

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  // Closes gaps of up to two cells between casters (where nothing at all was seen only small ones, see below): the
  // lowest of the neighborhoods' highest. Heights compare as encoded, 0 is not seen by any cascade.
  uint casters[5][5];
  uint x;
  uint y;
  [unroll]
  for (y = 0u; y < 5u; ++y) {
    [unroll]
    for (x = 0u; x < 5u; ++x) {
      casters[y][x] = g_NearMapT.Load(int3(int2(vThreadID.xy) + int2(x, y) - 2, COVER_MIP));
    }
  }
  uint encoded = 0xFFFFFFFFu;
  uint known = 0u;  // of the 3x3 cells
  [unroll]
  for (y = 1u; y < 4u; ++y) {
    [unroll]
    for (x = 1u; x < 4u; ++x) {
      uint highest = 0u;
      [unroll]
      for (uint i = 0u; i < 9u; ++i) {
        highest = max(highest, casters[y + i / 3u - 1u][x + i % 3u - 1u]);
      }
      encoded = min(encoded, highest);
      known += casters[y][x] != 0u ? 1u : 0u;
    }
  }
  // Keeps what it has. Single casters aren't a roof: with a low sun leaves are lit, but not the open ground below.
  if (encoded == 0u || known < 5u) return;

  const float height = WorldHeight(encoded);
  const int2 cell = HeightMapCell(int2(vThreadID.xy));
  const int2 texel = WorldMapTexel(cell);
  const uint tile = CoverTile(cell);
  if (u_tile[texel] != tile) {
    u_tile[texel] = tile;
    u_height[texel] = height;
    u_seen[texel] = 0.f;
    return;
  }
  const float previous = u_height[texel];
  const float seen = u_seen[texel];
  const float rise = seen < SETTLE_SECONDS ? SETTLE_RISE : RISE;
  u_height[texel] = clamp(height, previous - SINK * CUSTOM_PUDDLE_SECONDS, previous + rise * CUSTOM_PUDDLE_SECONDS);

  // Between the sides of the picture, whatever the height.
  const float2 from_camera = (float2(cell) + 0.5f) * COVER_CELL - float2(g_camera[3].w, g_camera[5].w);
  const float3 clip = ClipPosition(float3(from_camera.x, 0.f, from_camera.y));
  const bool in_view = clip.z > abs(clip.x) && dot(from_camera, from_camera) < SEEN_DISTANCE * SEEN_DISTANCE;
  u_seen[texel] = CUSTOM_SNOW_LEVEL > 0.f ? seen + (in_view ? CUSTOM_PUDDLE_SECONDS : 0.f) : 0.f;
}
