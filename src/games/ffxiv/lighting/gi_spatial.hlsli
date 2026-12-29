// Screen space GI, spatial filter (half res): 3x3 a-trous step GI_SPATIAL_STEP, weighted by
// view distance and normal similarity (normals from gi_prepass). The last pass
// (GI_SPATIAL_FINAL) applies the strength: the composite pixel shader has no mod constants.
#include "./gi_common.hlsli"

Texture2D<uint4> geometry : register(t0);  // gi_prepass: view position (float bits), packed normal
Texture2D<float4> source : register(t1);
RWTexture2D<float4> output : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
  uint2 size;
  output.GetDimensions(size.x, size.y);
  if (any(id.xy >= size)) return;

  const float4 center = source.Load(int3(id.xy, 0));
  if (center.a <= 0.f || center.a >= GI_MAX_DISTANCE) {
    output[id.xy] = center;
    return;
  }
  const float3 normal = GiUnpackNormal(geometry.Load(int3(id.xy, 0)).w);

  static const float kernel[2] = {0.5f, 0.25f};  // 1 2 1 / 4
  float3 sum = 0.f;
  float total = 0.f;
  [unroll]
  for (int y = -1; y <= 1; ++y) {
    [unroll]
    for (int x = -1; x <= 1; ++x) {
      const int2 texel = int2(id.xy) + int2(x, y) * GI_SPATIAL_STEP;
      if (any(texel < 0) || any(texel >= int2(size))) continue;
      const float4 value = source.Load(int3(texel, 0));
      const float3 sample_normal = GiUnpackNormal(geometry.Load(int3(texel, 0)).w);
      const float depth_weight = exp(-abs(value.a - center.a) / (0.03f * center.a));
      float normal_weight = saturate(dot(normal, sample_normal));  // ^8 as multiplies (fxc: pow = log + exp)
      normal_weight *= normal_weight;
      normal_weight *= normal_weight;
      normal_weight *= normal_weight;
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
