// Screen space GI, spatial filter (half res): 5x5 a-trous step GI_SPATIAL_STEP, weighted by
// view distance and normal similarity (normals from the full res G-buffer). The last pass
// (GI_SPATIAL_FINAL) applies the strength: the composite pixel shader has no mod constants.
#include "./gi_common.hlsli"

Texture2D<float4> view_position : register(t0);
Texture2D<float4> gbuffer : register(t1);
Texture2D<float4> source : register(t2);
RWTexture2D<float4> output : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
  uint2 size;
  output.GetDimensions(size.x, size.y);
  if (any(id.xy >= size)) return;
  uint2 full_size;
  view_position.GetDimensions(full_size.x, full_size.y);

  const float4 center = source.Load(int3(id.xy, 0));
  if (center.a <= 0.f || center.a >= GI_MAX_DISTANCE) {
    output[id.xy] = center;
    return;
  }
  const float3 normal = GiViewNormal(gbuffer.Load(int3(min(GiFullPixel(id.xy), int2(full_size) - 1), 0)));

  static const float kernel[3] = {0.375f, 0.25f, 0.0625f};
  float3 sum = 0.f;
  float total = 0.f;
  [unroll]
  for (int y = -2; y <= 2; ++y) {
    [unroll]
    for (int x = -2; x <= 2; ++x) {
      const int2 texel = int2(id.xy) + int2(x, y) * GI_SPATIAL_STEP;
      if (any(texel < 0) || any(texel >= int2(size))) continue;
      const float4 value = source.Load(int3(texel, 0));
      const float3 sample_normal = GiViewNormal(gbuffer.Load(int3(min(GiFullPixel(uint2(texel)), int2(full_size) - 1), 0)));
      const float depth_weight = exp(-abs(value.a - center.a) / (0.03f * center.a));
      const float normal_weight = pow(saturate(dot(normal, sample_normal)), 8.f);
      const float weight = kernel[abs(x)] * kernel[abs(y)] * depth_weight * normal_weight;
      sum += value.rgb * weight;
      total += weight;
    }
  }
  float3 filtered = sum / max(total, 1e-5f);
#if GI_SPATIAL_FINAL
  filtered *= max(CUSTOM_GI_STRENGTH, 0.f);
#endif
  output[id.xy] = float4(filtered, center.a);
}
