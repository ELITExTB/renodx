// The game's image behind the scene copy into the back buffer (after DLSS / FSR), reading a copy of
// it (t0): sharpening (RCAS), then film grain. With ReShade Before UI the decode pass sharpens and
// the encode pass adds the grain instead, around the effects.
#include "../common.hlsli"
#include "./rcas.hlsli"

Texture2D<float4> g_SourceT : register(t0);

float4 main(float4 vpos : SV_Position, float2 uv : TEXCOORD0) : SV_Target0 {
  const float alpha = g_SourceT.Load(int3(vpos.xy, 0)).a;
  return float4(ApplyGrainIntermediate(SharpenIntermediate(g_SourceT, int2(vpos.xy)), uv), alpha);
}
