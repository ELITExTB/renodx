#ifndef SRC_GAMES_FFXIV_PUDDLES_HEIGHT_MAP_HLSLI_
#define SRC_GAMES_FFXIV_PUDDLES_HEIGHT_MAP_HLSLI_

// Last frame's height map of the sky occlusion (the highest sun shadow caster), in the cells of the cover map.
#include "../ao/sky_occlusion_common.hlsli"
#include "./puddles_common.hlsli"

Buffer<float4> g_SkyData : register(t20);
Texture2D<uint> g_NearMapT : register(t21);

// The world's cell a texel of the height map's COVER_MIP lies in.
int2 HeightMapCell(int2 texel) {
  const float4 map = g_SkyData[SKY_DATA_NEAR_MAP];
  const float2 corner = g_SkyData[SKY_DATA_PARAMS].yw + float2(map.x, -map.y) - map.z;  // on whole cells (sky_occlusion_build)
  return int2(round(corner / COVER_CELL)) + texel;
}

float WorldHeight(uint encoded) {
  const float4 params = g_SkyData[SKY_DATA_PARAMS];  // x range, yzw the camera the map is centered on
  return params.z + (DecodeSkyHeight(encoded) - 0.5f) * params.x;
}

#endif  // SRC_GAMES_FFXIV_PUDDLES_HEIGHT_MAP_HLSLI_
