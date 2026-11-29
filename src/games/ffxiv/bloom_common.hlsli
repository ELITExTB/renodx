// Bloom pyramid (compute): 13 tap downsample and 3x3 tent upsample after Jimenez,
// "Next Generation Post Processing in Call of Duty: Advanced Warfare" (SIGGRAPH 2014).
// The game's bright pass output is gamma 2.0 encoded (sqrt), the pyramid works in linear light
// and the final pass encodes again for the game's merge.
#include "./shared.h"

SamplerState s_linear_clamp : register(s15);
Texture2D<float4> t_source : register(t20);  // finer level (downsample) / coarser level (upsample)
Texture2D<float4> t_detail : register(t21);  // upsample only: the level being written
RWTexture2D<float4> u_output : register(u0);
