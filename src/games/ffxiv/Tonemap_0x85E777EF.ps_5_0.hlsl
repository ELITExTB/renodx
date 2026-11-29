// Tone map pass: exposure, gamma 2.0 decode, luminance driven tint LUT (1024x1), sqrt encode.
// Vanilla relies on the saturate copy (0xF8F57F0A) afterwards for the SDR clip.
#include "./common.hlsli"
#include "./motion_blur.hlsli"

cbuffer cCommonTexParam : register(b0) {
  float4 cCommonTexParam : packoffset(c0);
}

cbuffer cToneMapParam : register(b1) {
  float4 cToneMapParam[2] : packoffset(c0);
}

SamplerState sInputS_s : register(s0);
SamplerState sToneMapS_s : register(s1);
Texture2D<float4> sInputT : register(t0);
Texture2D<float4> sToneMapT : register(t1);

void main(
    float4 v0 : SV_POSITION0,
    float2 v1 : TEXCOORD0,
    out float4 o0 : SV_TARGET0) {
  float4 r0 = sInputT.Sample(sInputS_s, v1.xy);
  r0.xyz = max(float3(0, 0, 0), r0.xyz);
  r0.xyz = ApplyMotionBlur(sInputT, sInputS_s, v1.xy, r0.xyz, v0.xy);  // mod: off by default
  o0.w = r0.w;
  r0.xyz = cCommonTexParam.yyy * r0.xyz;
  r0.xyz = r0.xyz * r0.xyz;
  float luminance = dot(r0.xyz, float3(0.298909992, 0.586610019, 0.114480004));
  luminance = saturate(cToneMapParam[0].z * luminance);
  float2 lut_coord = float2(lerp(cToneMapParam[1].x, cToneMapParam[1].y, luminance), 0.5);
  float3 tint = sToneMapT.Sample(sToneMapS_s, lut_coord).xyz;
  r0.xyz = tint * r0.xyz;

  // vanilla
  // o0.xyz = sqrt(r0.xyz);

  // RenoDX: the tint LUT is relative (coordinate clamped at 1), so above its range it
  // simply extends linearly. Map that extended vanilla signal in display linear.
  // The output is converted to the intermediate (game brightness relative to the UI) here, as the
  // tone map always runs; the color grading 0x1F264D17 is skipped in some places (housing, gpose).
  float3 encoded = sqrt(r0.xyz);
  if (RENODX_TONE_MAP_TYPE == TONE_MAP_TYPE_VANILLA) {
    // Vanilla clips in the saturate copy 0xF8F57F0A; clip here, before the brightness scale.
    o0.xyz = renodx::draw::RenderIntermediatePass(DecodeGame(saturate(encoded)));
    return;
  }

  float3 hdr = DecodeGame(encoded);
  // Vanilla clips every channel at 1, which turns bright saturated lights towards the strongest
  // channels (purple neon -> pink). Hue Shift blends the HDR hue towards that clipped look,
  // brightness and chrominance stay from the HDR signal. Where the clip went (nearly) white, its
  // hue carries no information: the shift fades out with the clipped color's share of chroma,
  // otherwise full strength would turn those cores grey.
  if (CUSTOM_HUE_SHIFT > 0.f) {
    float3 vanilla = DecodeGame(saturate(encoded));
    float hdr_chroma = length(renodx::color::oklab::from::BT709(hdr).yz);
    float vanilla_chroma = length(renodx::color::oklab::from::BT709(vanilla).yz);
    float hue_strength = CUSTOM_HUE_SHIFT * saturate(vanilla_chroma / max(hdr_chroma, 1e-6f));
    hdr = renodx::color::correct::Hue(hdr, vanilla, hue_strength);
  }
  if (RENODX_TONE_MAP_TYPE == TONE_MAP_TYPE_PSYCHOV) {
    hdr = ApplyPsychoV(hdr);
  } else {
    hdr *= RENODX_TONE_MAP_EXPOSURE;
  }
  hdr = ApplyGrain(hdr, v1.xy);
  o0.xyz = renodx::draw::RenderIntermediatePass(hdr);
}
