// Bloom pyramid (compute): 13 tap downsample and 3x3 tent upsample after Jimenez,
// "Next Generation Post Processing in Call of Duty: Advanced Warfare" (SIGGRAPH 2014).
// Works on the bright pass output as it is (sqrt encoded), like the game's own blur. Glare adds
// star streaks, Convolution a star convolved by FFT (bloom_fft.hlsli), also in the sqrt encoding.
#include "../shared.h"

SamplerState s_linear_clamp : register(s15);
Texture2D<float4> t_source : register(t20);  // finer level (downsample) / coarser level (upsample)
Texture2D<float4> t_detail : register(t21);  // upsample only: the level being written
RWTexture2D<float4> u_output : register(u0);

// Glare: per texel attenuation of the streaks, their length at the bright pass resolution, by the
// Glare Length setting: 0 / 100 / 200 % fall to 1 / e after about 7 / 12 / 25 texels (100 % is the
// tested default, 0.93-0.965 read as too long).
float GlareAttenuation() {
  const float ray_length = clamp(CUSTOM_BLOOM_GLARE_LENGTH, 0.f, 2.f);
  return ray_length < 1.f ? lerp(0.86f, 0.9225f, ray_length) : lerp(0.9225f, 0.96f, ray_length - 1.f);
}

// Glare / Convolution: mostly the brightest sources get stars (lamps, the sun, spell cores, neon):
// the bright pass weighted by light / (light + kStreakKnee) (light = its square), a soft
// threshold. The bright pass varies a lot between scenes (its scene is scaled by the game's bloom
// alpha): a hard threshold of 1.5 left no streaks in Solution Nine, streaks in linear light were
// 100x too strong at Gridania's lamps. In the sqrt encoding they scale like the glow.
static const float kStreakKnee = 0.5f;

float3 StarSource(float3 color) {
  const float3 light = color * color;
  return color * light / (light + kStreakKnee);
}
