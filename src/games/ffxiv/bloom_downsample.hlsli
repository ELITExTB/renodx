// 13 tap downsample: four 2x2 corner boxes (0.125 each) and the center box (0.5), each box from
// bilinear taps. BLOOM_PREFILTER: first level, decodes the bright pass and weights the boxes
// with 1 / (1 + luma) (Karis average) so single bright pixels don't flicker.
#include "./bloom_common.hlsli"

float4 Tap(float2 uv) {
  float4 color = t_source.SampleLevel(s_linear_clamp, uv, 0);
#ifdef BLOOM_PREFILTER
  // Decoding after the bilinear tap is slightly low on sharp edges, the boxes average anyway.
  color.rgb *= color.rgb;
#endif
  return color;
}

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  uint2 size, source_size;
  u_output.GetDimensions(size.x, size.y);
  t_source.GetDimensions(source_size.x, source_size.y);
  if (any(vThreadID.xy >= size)) return;

  const float2 uv = (float2(vThreadID.xy) + 0.5f) / float2(size);
  const float2 texel = 1.f / float2(source_size);

  float4 a = Tap(uv + texel * float2(-2.f, -2.f));
  float4 b = Tap(uv + texel * float2(0.f, -2.f));
  float4 c = Tap(uv + texel * float2(2.f, -2.f));
  float4 d = Tap(uv + texel * float2(-1.f, -1.f));
  float4 e = Tap(uv + texel * float2(1.f, -1.f));
  float4 f = Tap(uv + texel * float2(-2.f, 0.f));
  float4 g = Tap(uv);
  float4 h = Tap(uv + texel * float2(2.f, 0.f));
  float4 i = Tap(uv + texel * float2(-1.f, 1.f));
  float4 j = Tap(uv + texel * float2(1.f, 1.f));
  float4 k = Tap(uv + texel * float2(-2.f, 2.f));
  float4 l = Tap(uv + texel * float2(0.f, 2.f));
  float4 m = Tap(uv + texel * float2(2.f, 2.f));

  float4 boxes[5] = {(d + e + i + j) * 0.25f, (a + b + f + g) * 0.25f, (b + c + g + h) * 0.25f,
                     (f + g + k + l) * 0.25f, (g + h + l + m) * 0.25f};
  float4 sum = 0.f;
  float weight_sum = 0.f;
  [unroll] for (uint box = 0; box < 5u; ++box) {
    float weight = (box == 0u) ? 0.5f : 0.125f;
#ifdef BLOOM_PREFILTER
    weight *= rcp(1.f + dot(boxes[box].rgb, float3(0.2126f, 0.7152f, 0.0722f)));
#endif
    sum += boxes[box] * weight;
    weight_sum += weight;
  }
  u_output[vThreadID.xy] = max(sum / weight_sum, 0.f);
}
