// ReShade Before UI: copy of the back buffer after the effects -> the game's image again.
#include "./reshade_before_ui_common.hlsli"

float4 main(float4 vpos : SV_Position, float2 uv : TEXCOORD0) : SV_Target0 {
  const float4 color = g_SourceT.Load(int3(vpos.xy, 0));
  return float4(SwapChainToIntermediate(color.rgb), color.a);
}
