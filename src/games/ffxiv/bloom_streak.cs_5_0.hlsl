// Bloom, Glare: star streaks (after Kawase, "Frame Buffer Postprocessing Effects in DOUBLE-S.T.E.A.L
// (Wreckless)", GDC 2003; own implementation), at the bright pass resolution (thin rays; on the
// first pyramid level they came out wide and read as a round halo), in its sqrt encoding like the
// glow. Per axis three passes of 4 taps along the axis, 1, 4 and 16 texels
// apart, weighted attenuation^distance: together every texel 0..63 along the axis exactly once with
// attenuation^k. Both directions in one dispatch (+ into u0, - into u1); the last pass adds both,
// halved, to the accumulator of the axes before (t22, unbound for the first axis).
// CUSTOM_PASS_0/1: the axis in texels, CUSTOM_PASS_2: the tap distance, CUSTOM_PASS_3: the stage
// (0: reads the bright pass and keeps mostly its brightest sources, 1: middle, 2: last).
#include "./bloom_common.hlsli"

Texture2D<float4> t_accum : register(t22);
RWTexture2D<float4> u_negative : register(u1);

// Mostly the brightest sources get streaks (lamps, the sun, spell cores, neon): the bright pass
// weighted by light / (light + kStreakKnee) (light = its square), a soft threshold. The bright
// pass varies a lot between scenes (its scene is scaled by the game's bloom alpha): a hard
// threshold of 1.5 left no streaks in Solution Nine, streaks in linear light were 100x too strong
// at Gridania's lamps. In the sqrt encoding they scale like the glow.
static const float kStreakKnee = 0.5f;

float3 Tap(Texture2D<float4> source, float2 uv, bool first) {
  if (any(uv < 0.f) || any(uv > 1.f)) return 0.f;  // no smearing of the border texels
  const float3 color = source.SampleLevel(s_linear_clamp, uv, 0).rgb;
  if (!first) return color;
  const float3 light = color * color;
  return color * light / (light + kStreakKnee);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
  uint2 size;
  u_output.GetDimensions(size.x, size.y);
  if (any(id.xy >= size)) return;

  const float2 uv = (float2(id.xy) + 0.5f) / float2(size);
  const float2 step_uv = float2(CUSTOM_PASS_0, CUSTOM_PASS_1) * CUSTOM_PASS_2 / float2(size);
  const bool first = CUSTOM_PASS_3 < 0.5f;
  // Red reaches slightly further than blue: a faint color fringe along the streaks.
  const float3 attenuation = saturate(GlareAttenuation() + float3(0.012f, 0.f, -0.015f));

  float3 positive = 0.f;
  float3 negative = 0.f;
  [unroll] for (int j = 0; j < 4; ++j) {
    const float3 weight = pow(attenuation, float(j) * CUSTOM_PASS_2);
    const float2 offset = step_uv * float(j);
    positive += weight * Tap(t_source, uv + offset, first);
    negative += weight * Tap(t_detail, uv - offset, first);
  }

  if (CUSTOM_PASS_3 > 1.5f) {
    u_output[id.xy] = float4(t_accum.Load(int3(id.xy, 0)).rgb + (positive + negative) * 0.5f, 0.f);
  } else {
    u_output[id.xy] = float4(positive, 0.f);
    u_negative[id.xy] = float4(negative, 0.f);
  }
}
