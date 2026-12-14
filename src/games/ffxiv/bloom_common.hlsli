// Bloom pyramid (compute): 13 tap downsample and 3x3 tent upsample after Jimenez,
// "Next Generation Post Processing in Call of Duty: Advanced Warfare" (SIGGRAPH 2014).
// Works on the bright pass output as it is (sqrt encoded), like the game's own blur. Glare adds
// star streaks drawn in linear light (bloom_streak).
#include "./shared.h"

SamplerState s_linear_clamp : register(s15);
Texture2D<float4> t_source : register(t20);  // finer level (downsample) / coarser level (upsample)
Texture2D<float4> t_detail : register(t21);  // upsample only: the level being written
RWTexture2D<float4> u_output : register(u0);

// Glare: per texel attenuation of the streaks (their length, at the bright pass resolution: 1 / e
// after 10 to 18 texels, 0.93-0.965 read as too long), by the radius setting.
float GlareAttenuation() {
  return lerp(0.90f, 0.945f, saturate(CUSTOM_BLOOM_RADIUS * 0.5f));
}
