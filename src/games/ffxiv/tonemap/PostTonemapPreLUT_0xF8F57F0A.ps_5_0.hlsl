// Saturate copy between tone map and LUT. This is the actual SDR clip of the game.
// The image is already in the intermediate here (see 0x85E777EF), which clips vanilla itself:
// only negatives are removed, a saturate would clip a raised game brightness.
#include "../common.hlsli"

SamplerState sInputS_s : register(s0);
Texture2D<float4> sInputT : register(t0);

void main(
    float4 v0 : SV_POSITION0,
    float2 v1 : TEXCOORD0,
    out float4 o0 : SV_TARGET0) {
  float4 r0 = sInputT.Sample(sInputS_s, v1.xy);

  // vanilla
  // o0.xyzw = saturate(r0.xyzw);

  o0 = float4(max(r0.rgb, 0.f), saturate(r0.a));
}
