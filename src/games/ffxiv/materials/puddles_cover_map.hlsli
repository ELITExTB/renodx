#ifndef SRC_GAMES_FFXIV_PUDDLES_COVER_MAP_HLSLI_
#define SRC_GAMES_FFXIV_PUDDLES_COVER_MAP_HLSLI_

#include "../ao/sky_occlusion_common.hlsli"
#include "./puddles_common.hlsli"

Texture2D<float> g_CoverHeightT : register(t23);  // puddles_cover, unbound: no height map
Texture2D<uint> g_CoverTileT : register(t24);

static const float COVER_MIN_HEIGHT = 2.f;  // meters above the ground, full cover a meter higher: above characters

// 0..1: a roof (tree, bridge) above the point, from the cover map. above_ground: the point's height above
// the ground below it, 0 if unknown; a roof high enough above the ground covers everything below it.
float Cover(float3 world, float above_ground, float3 camera) {
  uint2 map_size;
  g_CoverTileT.GetDimensions(map_size.x, map_size.y);
  if (map_size.x == 0u) return 0.f;

  // 3x3 cells with quadratic weights: smooth edges.
  const float2 position = world.xz / COVER_CELL;
  const float2 f = frac(position);
  const float2 weights[3] = {0.5f * (1.f - f) * (1.f - f), 0.75f - (f - 0.5f) * (f - 0.5f), 0.5f * f * f};
  float covered = 0.f;
  [unroll]
  for (int y = 0; y < 3; ++y) {
    [unroll]
    for (int x = 0; x < 3; ++x) {
      const int2 cell = int2(floor(position)) + int2(x - 1, y - 1);
      const int3 texel = int3(WorldMapTexel(cell), 0);
      if (g_CoverTileT.Load(texel) != CoverTile(cell)) continue;
      const float roof = g_CoverHeightT.Load(texel) - world.y;
      covered += weights[x].x * weights[y].y
                 * max(saturate(roof - COVER_MIN_HEIGHT),
                       saturate(roof * 4.f - 1.f) * saturate(roof + above_ground - COVER_MIN_HEIGHT));
    }
  }
  // The max filter widens roofs by up to a cell: only the inner half counts, walls keep their wet foot.
  const float2 edge = abs(world.xz - camera.xz) / SKY_NEAR_HALF_EXTENT;
  return smoothstep(0.5f, 1.f, covered) * saturate((1.f - max(edge.x, edge.y)) / 0.15f);
}

#endif  // SRC_GAMES_FFXIV_PUDDLES_COVER_MAP_HLSLI_
