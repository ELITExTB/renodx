// Film grain on the game's image behind the scene copy into the back buffer (after DLSS / FSR),
// reading a copy of it (t0). With ReShade Before UI the encode pass applies it instead.
#include "./common.hlsli"

Texture2D<float4> g_SourceT : register(t0);

float4 main(float4 vpos : SV_Position, float2 uv : TEXCOORD0) : SV_Target0 {
  const float4 color = g_SourceT.Load(int3(vpos.xy, 0));
  return float4(ApplyGrainIntermediate(color.rgb, uv), color.a);
}
