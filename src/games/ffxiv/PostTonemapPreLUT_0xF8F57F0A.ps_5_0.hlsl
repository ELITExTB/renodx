// Saturate copy between tone map and LUT. This is the actual SDR clip of the game.
#include "./common.hlsli"

SamplerState sInputS_s : register(s0);
Texture2D<float4> sInputT : register(t0);

void main(
    float4 v0 : SV_POSITION0,
    float2 v1 : TEXCOORD0,
    out float4 o0 : SV_TARGET0) {
  float4 r0 = sInputT.Sample(sInputS_s, v1.xy);

  // vanilla
  // o0.xyzw = saturate(r0.xyzw);

  if (RENODX_TONE_MAP_TYPE == TONE_MAP_TYPE_VANILLA) {
    o0 = saturate(r0);
  } else {
    o0 = float4(max(r0.rgb, 0.f), saturate(r0.a));
  }
}
