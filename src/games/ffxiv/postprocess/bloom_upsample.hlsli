// Upsample: 3x3 tent of the coarser level (t_source), blended over the level being written
// (t_detail). BLOOM_FINAL: the last step onto the bright pass resolution, only the tent (plus
// Glare's streaks or Convolution's stars).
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
#ifdef BLOOM_GLARE
  // Glare: the streaks (t21, sqrt encoded like the glow) added. Each axis sums both directions
  // halved, its geometric series is about 1 / (1 - attenuation): scaled by (1 - attenuation),
  // longer streaks spread their energy instead of adding it.
  const float3 streaks = max(t_detail.Load(int3(vThreadID.xy, 0)).rgb, 0.f);
  const float streak_scale = (1.f - GlareAttenuation()) * 6.f * CUSTOM_BLOOM_GLARE;
  result.rgb += streaks * streak_scale;
#endif
#ifdef BLOOM_CONVOLUTION
  // Convolution: the stars (t21, the FFT grid, the bright pass in its window; unbound when Glare
  // is 0). Each channel's kernel sums to 1; kStarEnergy gives the star Glare's energy: its three
  // axes sum about 1 / (1 - attenuation) each, times streak_scale = (1 - attenuation) * 6 * Glare
  // makes 18 * Glare. Clamped to the window's texel centers: the border may hold light that
  // wrapped around.
  static const float kStarEnergy = 18.f;
  const float2 active = float2(BLOOM_FFT_ACTIVE_WIDTH, BLOOM_FFT_ACTIVE_HEIGHT);
  const float2 grid_texel = clamp(uv * active, 0.5f, active - 0.5f) + float2(BLOOM_FFT_PAD_X, BLOOM_FFT_PAD_Y);
  const float3 stars = t_detail.SampleLevel(s_linear_clamp, grid_texel / float2(BLOOM_FFT_WIDTH, BLOOM_FFT_HEIGHT), 0).rgb;
  result.rgb += max(stars, 0.f) * (kStarEnergy * CUSTOM_BLOOM_GLARE);
#endif
#else
  // Lerp keeps the result a normalized blend of all levels; each level gets (1 - scatter) and
  // passes scatter on to the wider ones. The radius setting moves the weight outwards. At 0.7 the
  // three coarsest levels took ~34 % and read as a bright haze over the whole picture; at 0.55
  // the finest level keeps ~45 %, the three coarsest ~17 %.
  float4 detail = t_detail.Load(int3(vThreadID.xy, 0));
#ifdef BLOOM_GLARE
  // Glare: each level gets an explicit share of the glow, a strong narrow core and a long faint
  // veil falling off like a lens / eye's veiling glare (Spencer et al. 1995), the radius moving
  // weight from the narrow to the wide set. As a blend per level (CUSTOM_PASS_0 = the level being
  // written): scatter = weight of the coarser levels / weight of this and the coarser ones, so
  // level i ends up with exactly its weight (sum 1). The three coarsest levels get 7 % (radius 0),
  // 21 % (100) or 35 % (200), about Pyramid's 6 / 17 / 34 % with a stronger core. Melchior's
  // 19-40 % (in linear light) washed over the whole screen, 12-28 % made the radius too weak.
  static const float kNarrow[6] = {0.62f, 0.22f, 0.09f, 0.04f, 0.02f, 0.01f};
  static const float kWide[6] = {0.30f, 0.20f, 0.15f, 0.13f, 0.11f, 0.11f};
  const float spread = saturate(CUSTOM_BLOOM_RADIUS * 0.5f);
  const uint level = uint(CUSTOM_PASS_0);
  float coarser = 0.f;
  float total = 0.f;
  [unroll] for (uint i = 0u; i < 6u; ++i) {
    const float weight = lerp(kNarrow[i], kWide[i], spread);
    if (i > level) coarser += weight;
    if (i >= level) total += weight;
  }
  float scatter = coarser / max(total, 1e-6f);
#else
  float scatter = 0.4f + 0.15f * clamp(CUSTOM_BLOOM_RADIUS, 0.f, 2.f);  // radius 0-200 %: 0.4-0.7
#endif
  float4 result = max(lerp(detail, tent, scatter), 0.f);
#endif
  u_output[vThreadID.xy] = result;
}
