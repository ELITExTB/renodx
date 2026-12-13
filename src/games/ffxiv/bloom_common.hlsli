// Bloom pyramid (compute): 13 tap downsample and 3x3 tent upsample after Jimenez,
// "Next Generation Post Processing in Call of Duty: Advanced Warfare" (SIGGRAPH 2014).
// Pyramid works on the bright pass output as it is (sqrt encoded), like the game's own blur. Glare
// works in linear light (decoded at the first level, encoded again at the end) and adds streaks.
#include "./shared.h"

SamplerState s_linear_clamp : register(s15);
Texture2D<float4> t_source : register(t20);  // finer level (downsample) / coarser level (upsample)
Texture2D<float4> t_detail : register(t21);  // upsample only: the level being written
RWTexture2D<float4> u_output : register(u0);

// Glare: per texel attenuation of the streaks (their length), by the radius setting.
float GlareAttenuation() {
  return lerp(0.90f, 0.96f, saturate(CUSTOM_BLOOM_RADIUS * 0.5f));
}
