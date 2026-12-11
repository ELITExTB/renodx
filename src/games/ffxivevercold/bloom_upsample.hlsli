// Upsample: 3x3 tent of the coarser level (t_source), blended over the level being written
// (t_detail). BLOOM_FINAL: the last step onto the bright pass resolution, only the tent.
#include "./bloom_common.hlsli"

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  uint2 size, coarse_size;
  u_output.GetDimensions(size.x, size.y);
  t_source.GetDimensions(coarse_size.x, coarse_size.y);
  if (any(vThreadID.xy >= size)) return;

  const float2 uv = (float2(vThreadID.xy) + 0.5f) / float2(size);
  const float2 texel = 1.f / float2(coarse_size);

  float4 tent = t_source.SampleLevel(s_linear_clamp, uv, 0) * 4.f;
  tent += (t_source.SampleLevel(s_linear_clamp, uv + texel * float2(-1.f, 0.f), 0)
           + t_source.SampleLevel(s_linear_clamp, uv + texel * float2(1.f, 0.f), 0)
           + t_source.SampleLevel(s_linear_clamp, uv + texel * float2(0.f, -1.f), 0)
           + t_source.SampleLevel(s_linear_clamp, uv + texel * float2(0.f, 1.f), 0))
          * 2.f;
  tent += t_source.SampleLevel(s_linear_clamp, uv + texel * float2(-1.f, -1.f), 0)
          + t_source.SampleLevel(s_linear_clamp, uv + texel * float2(1.f, -1.f), 0)
          + t_source.SampleLevel(s_linear_clamp, uv + texel * float2(-1.f, 1.f), 0)
          + t_source.SampleLevel(s_linear_clamp, uv + texel * float2(1.f, 1.f), 0);
  tent *= 1.f / 16.f;

#ifdef BLOOM_FINAL
  // Only the levels: the bright pass itself is unblurred, its share would land on the lights
  // themselves and read as no glow at all (at 40 % it took most of the visible bloom).
  float4 result = max(tent, 0.f);
#else
  // Lerp keeps the result a normalized blend of all levels; each level gets (1 - scatter) and
  // passes scatter on to the wider ones. The radius setting moves the weight outwards. At 0.7 the
  // three coarsest levels took ~34 % and read as a bright haze over the whole picture; at 0.55
  // the finest level keeps ~45 %, the three coarsest ~17 %.
  float4 detail = t_detail.Load(int3(vThreadID.xy, 0));
  float scatter = 0.4f + 0.15f * clamp(CUSTOM_BLOOM_RADIUS, 0.f, 2.f);  // radius 0-200 %: 0.4-0.7
  float4 result = max(lerp(detail, tent, scatter), 0.f);
#endif
  u_output[vThreadID.xy] = result;
}
