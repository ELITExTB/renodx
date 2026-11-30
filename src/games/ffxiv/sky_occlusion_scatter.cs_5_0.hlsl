// Sky occlusion: writes the sun cascades' depth into the top down height maps.
// Every cascade texel is the first surface the sun hits, a real point in the world; reprojected
// into the height maps it keeps the highest one per texel (InterlockedMax). The roofs, tree tops
// and wall tops that cover the sky are all seen by the sun. Texels at the cleared depth (nothing
// drawn) and at the near plane (casters flattened onto it by the game's max(z, 1e-5)) are skipped.
//
// The near cascades are much finer than the near map: one thread takes a block of texels about
// one near map texel wide and writes only its highest point, instead of every texel contending
// for the same map texel.
#include "./sky_occlusion_common.hlsli"

Texture2D<float> g_CascadeAtlasT : register(t20);  // cascades stacked vertically, square
Buffer<float4> g_SkyData : register(t21);
RWTexture2D<uint> u_near_map : register(u0);       // mip 0
RWTexture2D<uint> u_far_map : register(u1);        // mip 0

static const uint MAX_BLOCK = 8u;

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  uint2 size;
  g_CascadeAtlasT.GetDimensions(size.x, size.y);
  if (any(vThreadID.xy >= size)) return;
  const uint cascade = vThreadID.y / size.x;
  if (cascade >= SKY_MAX_CASCADES) return;
  const float4x4 cascade_to_sky = LoadSkyMatrix(g_SkyData, SKY_DATA_CASCADES + cascade * 4u);
  if (cascade_to_sky[3].w != 1.f) return;  // all zero: no camera captured for this cascade

  // Block size: near map texel / cascade texel (a clip unit is half the cascade's width).
  const float4 near_map = g_SkyData[SKY_DATA_NEAR_MAP];
  const float cascade_texel = length(float2(cascade_to_sky[0].x, cascade_to_sky[1].x)) * 2.f / size.x;
  const float near_texel = 2.f * near_map.z / SKY_HEIGHT_MAP_SIZE;
  const uint block = (uint)clamp(exp2(floor(log2(max(near_texel / cascade_texel, 1.f)))), 1.f, float(MAX_BLOCK));
  const uint2 local = uint2(vThreadID.x, vThreadID.y - cascade * size.x);
  if (any(local % block != 0u)) return;

  float best_height = -1.f;
  float2 best_xy = 0.f;
  [loop] for (uint y = 0u; y < block; ++y) {
    [loop] for (uint x = 0u; x < block; ++x) {
      const uint2 texel = local + uint2(x, y);
      const float depth = g_CascadeAtlasT.Load(int3(texel.x, texel.y + cascade * size.x, 0));
      if (!(depth > 1e-4f && depth < 0.99999f)) continue;
      // The game's cascade viewports start half a texel in (FFXIV's half pixel offset), so texel x
      // is at clip x = 2 * x / size - 1.
      const float2 cascade_uv = float2(texel) / float(size.x);
      const float3 sky = mul(cascade_to_sky, float4(cascade_uv.x * 2.f - 1.f, 1.f - cascade_uv.y * 2.f, depth, 1.f)).xyz;
      if (sky.z >= 1.f) continue;  // below the range
      const float height = 1.f - sky.z;
      if (height > best_height) {
        best_height = height;
        best_xy = sky.xy;
      }
    }
  }
  if (best_height < 0.f) return;

  const uint encoded = EncodeSkyHeight(best_height);
  uint ignored;
  const float2 near_uv = SkyMapUv(best_xy, near_map);
  if (InsideSkyMap(near_uv)) InterlockedMax(u_near_map[uint2(near_uv * SKY_HEIGHT_MAP_SIZE)], encoded, ignored);
  const float2 far_uv = SkyMapUv(best_xy, g_SkyData[SKY_DATA_FAR_MAP]);
  if (InsideSkyMap(far_uv)) InterlockedMax(u_far_map[uint2(far_uv * SKY_HEIGHT_MAP_SIZE)], encoded, ignored);
}
