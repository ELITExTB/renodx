// ReShade Before UI: back buffer copy -> the game's encoding again, after the effects.
#include "./reshade_before_ui_common.hlsli"

float4 main(float4 vpos : SV_Position, float2 uv : TEXCOORD0) : SV_Target0 {
  const float4 color = g_SourceT.Load(int3(vpos.xy, 0));
  return float4(SwapChainToIntermediate(color.rgb), color.a);
}
