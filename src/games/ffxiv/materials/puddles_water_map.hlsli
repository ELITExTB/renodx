#ifndef SRC_GAMES_FFXIV_PUDDLES_WATER_MAP_HLSLI_
#define SRC_GAMES_FFXIV_PUDDLES_WATER_MAP_HLSLI_

#include "./puddles_common.hlsli"

Texture2D<uint> g_WaterT : register(t26);  // puddles_water

// 0..1: the point lies below the game's water, from the water map.
float Submerged(float3 world) {
  // 3x3 cells with quadratic weights, as far as there is water: the shore follows its height.
  const float2 position = world.xz / WATER_CELL;
  const float2 f = frac(position);
  const float2 weights[3] = {0.5f * (1.f - f) * (1.f - f), 0.75f - (f - 0.5f) * (f - 0.5f), 0.5f * f * f};
  float2 sums = 0.f;
  [unroll]
  for (int y = 0; y < 3; ++y) {
    [unroll]
    for (int x = 0; x < 3; ++x) {
      const int2 cell = int2(floor(position)) + int2(x - 1, y - 1);
      float height;  // above the point
      if (!DecodeGround(g_WaterT.Load(int3(WorldMapTexel(cell), 0)), GroundTile(cell), world.y, height)) continue;
      sums += weights[x].x * weights[y].y * float2(height, 1.f);
    }
  }
  // On a flat beach the ground stays within those 10 cm beyond the last cell with water: without the second
  // term it ended at the cell's edge. A point below the water has at least its own cell, a quarter.
  return sums.y > 0.f ? smoothstep(-0.1f, 0.f, sums.x / sums.y) * smoothstep(0.f, 0.25f, sums.y) : 0.f;
}

#endif  // SRC_GAMES_FFXIV_PUDDLES_WATER_MAP_HLSLI_
