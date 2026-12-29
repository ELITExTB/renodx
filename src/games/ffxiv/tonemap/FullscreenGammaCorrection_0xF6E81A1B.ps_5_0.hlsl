// Fullscreen pass: in-game gamma (power on the encoded image) and an optional 3D filter LUT.
// Runs on the intermediate image (2.2 encoded, UI white = 1).
#include "../common.hlsli"

cbuffer cToneMapParam : register(b0) {
  float4 cToneMapParam[2] : packoffset(c0);
}

SamplerState sInputS_s : register(s0);
SamplerState sLUTS_s : register(s1);
Texture2D<float4> sInputT : register(t0);
Texture3D<float4> sLUTT : register(t1);

float3 SampleFilterLut(float3 color) {
  float3 lut = sLUTT.Sample(sLUTS_s, color * 0.9375 + 0.03125).xyz;
  return lerp(color, lut, cToneMapParam[0].z);
}

void main(
    float4 v0 : SV_POSITION0,
    float2 v1 : TEXCOORD0,
    out float4 o0 : SV_TARGET0) {
  float4 r0 = sInputT.Sample(sInputS_s, v1.xy);

  if (RENODX_TONE_MAP_TYPE == TONE_MAP_TYPE_VANILLA) {
    r0.xyz = saturate(r0.xyz);
    r0.xyz = exp2(log2(r0.xyz) * cToneMapParam[0].www);
    if (0 < cToneMapParam[0].z) {
      r0.xyz = SampleFilterLut(r0.xyz);
    }
    o0 = r0;
    return;
  }

  // RenoDX: the gamma power is skipped (brightness comes from the RenoDX sliders).
  // The filter LUT is SDR only, so it goes through the bridge.
  if (0 < cToneMapParam[0].z) {
    float3 hdr = DecodeGame(max(r0.xyz, 0.f));
    SdrBridge bridge;
    float3 sdr = BridgeToSdr(hdr, RENODX_PEAK_WHITE_NITS / RENODX_GRAPHICS_WHITE_NITS, bridge);
    float3 filtered = DecodeGame(saturate(SampleFilterLut(EncodeGame(sdr))));
    r0.xyz = EncodeGame(BridgeFromSdr(filtered, bridge, hdr));
  }
  o0 = r0;
}
