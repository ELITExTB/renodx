// ReShade Before UI: copy of the game's image -> the swap chain's back buffer, for the effects.
#include "./reshade_before_ui_common.hlsli"

float4 main(float4 vpos : SV_Position, float2 uv : TEXCOORD0) : SV_Target0 {
  const float4 color = g_SourceT.Load(int3(vpos.xy, 0));
  return float4(IntermediateToSwapChain(color.rgb), color.a);
}
