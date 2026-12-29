// ReShade Before UI: copy of the game's image -> the swap chain's back buffer, for the effects,
// sharpened (RCAS) before them.
#include "./reshade_before_ui_common.hlsli"
#include "../postprocess/rcas.hlsli"

float4 main(float4 vpos : SV_Position, float2 uv : TEXCOORD0) : SV_Target0 {
  const float alpha = g_SourceT.Load(int3(vpos.xy, 0)).a;
  return float4(IntermediateToSwapChain(SharpenIntermediate(g_SourceT, int2(vpos.xy))), alpha);
}
