// Upsample: 3x3 tent of the coarser level (t_source), blended over the level being written
// (t_detail). BLOOM_FINAL: the last step onto the bright pass resolution, the
// detail is the encoded bright pass itself and the result is encoded again for the game's merge.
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

  float4 detail = t_detail.Load(int3(vThreadID.xy, 0));
#ifdef BLOOM_FINAL
  detail.rgb *= detail.rgb;
#endif
  // Lerp keeps the result a normalized blend of all levels, so the bloom keeps the bright pass
  // energy; the radius setting moves the weight towards the wide levels. Each level gets
  // scatter^n: at 0.85 the coarsest level (screen wide haze) took about 40 %, at 0.6 it is ~5 %.
  float scatter = lerp(0.3f, 0.6f, saturate(CUSTOM_BLOOM_RADIUS));
  float4 result = max(lerp(detail, tent, scatter), 0.f);
#ifdef BLOOM_FINAL
  result.rgb = sqrt(result.rgb);
#endif
  u_output[vThreadID.xy] = result;
}
