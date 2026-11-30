// Sky occlusion: writes the sun cascades' depth into the top down height map.
// Every cascade texel is the first surface the sun hits, a real point in the world; reprojected
// into the height map it keeps the highest one per texel (InterlockedMax). The roofs, tree tops
// and wall tops that cover the sky are all seen by the sun. Texels at the cleared depth (nothing
// drawn) and at the near plane (casters flattened onto it by the game's max(z, 1e-5)) are skipped.
#include "./sky_occlusion_common.hlsli"

Texture2D<float> g_CascadeAtlasT : register(t20);  // cascades stacked vertically, square
Buffer<float4> g_SkyData : register(t21);
RWTexture2D<uint> u_height_map : register(u0);    // mip 0

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  uint2 size;
  g_CascadeAtlasT.GetDimensions(size.x, size.y);
  if (any(vThreadID.xy >= size)) return;
  const uint cascade = vThreadID.y / size.x;
  if (cascade >= SKY_MAX_CASCADES) return;

  const float depth = g_CascadeAtlasT.Load(int3(vThreadID.xy, 0));
  if (!(depth > 1e-4f && depth < 0.99999f)) return;

  // The game's cascade viewports start half a texel in (FFXIV's half pixel offset), so texel x
  // is at clip x = 2 * x / size - 1.
  const float2 cascade_uv = float2(vThreadID.x, vThreadID.y - cascade * size.x) / float(size.x);
  const float4 clip = float4(cascade_uv.x * 2.f - 1.f, 1.f - cascade_uv.y * 2.f, depth, 1.f);
  const float4x4 cascade_to_map = LoadSkyMatrix(g_SkyData, SKY_DATA_CASCADES + cascade * 4u);
  if (cascade_to_map[3].w != 1.f) return;  // all zero: no camera captured for this cascade
  const float3 map = mul(cascade_to_map, clip).xyz;
  const float2 map_uv = float2(0.5f + 0.5f * map.x, 0.5f - 0.5f * map.y);
  if (any(map_uv < 0.f) || any(map_uv >= 1.f) || map.z >= 1.f) return;

  uint ignored;
  InterlockedMax(u_height_map[uint2(map_uv * SKY_HEIGHT_MAP_SIZE)], EncodeSkyHeight(1.f - map.z), ignored);
}
