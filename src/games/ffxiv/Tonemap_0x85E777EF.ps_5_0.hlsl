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
Texture2D<float> sAODebugT : register(t10);  // bound by the addon for the AO debug view
Texture2D<float4> sGIDebugT : register(t11);  // bound by the addon for the GI debug view (half res)

void main(
    float4 v0 : SV_POSITION0,
    float2 v1 : TEXCOORD0,
    out float4 o0 : SV_TARGET0) {
  float4 r0 = sInputT.Sample(sInputS_s, v1.xy);
  if (CUSTOM_AO_DEBUG != 0.f) {
    uint2 ao_size, screen_size;
    sAODebugT.GetDimensions(ao_size.x, ao_size.y);
    sInputT.GetDimensions(screen_size.x, screen_size.y);
    if (ao_size.x != 0u) {
      int2 ao_pixel = int2(v0.xy * float2(ao_size) / float2(screen_size));
      float ao = saturate(sAODebugT.Load(int3(ao_pixel, 0)));
      o0 = float4(renodx::draw::RenderIntermediatePass(DecodeGame(ao.xxx)), r0.w);
      return;
    }
  }
  if (CUSTOM_GI_DEBUG != 0.f) {
    uint2 gi_size, screen_size;
    sGIDebugT.GetDimensions(gi_size.x, gi_size.y);
    sInputT.GetDimensions(screen_size.x, screen_size.y);
    if (gi_size.x != 0u) {
      // The bounce light alone (light buffer units, strength applied), brightened and rolled off.
      int2 gi_pixel = int2(v0.xy * float2(gi_size) / float2(screen_size));
      float3 gi = max(sGIDebugT.Load(int3(gi_pixel, 0)).rgb, 0.f) * 4.f;
      o0 = float4(renodx::draw::RenderIntermediatePass(gi / (1.f + gi)), r0.w);
      return;
    }
  }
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
  // channels (purple neon -> pink). Hue Shift brings that hue shift into HDR: after the tone
  // mapper, the hue (only) is pulled towards a per channel Uncharted 2 curve of the HDR color,
  // a soft stand-in for the clip (the approach of the original RenoDX FFXIV mod). Saturation and
  // brightness stay the tone mapper's. Unlike the hard clip, the soft curve never reaches plain
  // white, so the cores of bright lights keep a hue (pink, not white or blue), and it turns
  // midtones less: skin and blonde hair move a little towards yellow (measured +13 deg in
  // OKLab), not all the way to the clip's (+55 deg, which read as lime with the HDR chroma),
  // while neon gets most of the vanilla shift (purple 273 -> 287 deg, clip 295).
  float3 hue_reference = 0.f;
  if (CUSTOM_HUE_SHIFT > 0.f) {
    hue_reference = renodx::tonemap::uncharted2::BT709(max(hdr, 0.f));
  }
  if (RENODX_TONE_MAP_TYPE == TONE_MAP_TYPE_PSYCHOV) {
    hdr = ApplyPsychoV(hdr);
  } else if (RENODX_TONE_MAP_TYPE == TONE_MAP_TYPE_RENODRT) {
    hdr = ApplyRenoDRT(hdr);
  } else {
    hdr *= RENODX_TONE_MAP_EXPOSURE;
  }
  if (CUSTOM_HUE_SHIFT > 0.f) {
    hdr = SanitizeColor(renodx::color::correct::Hue(hdr, hue_reference, CUSTOM_HUE_SHIFT), hdr);
  }
  // Film grain: after the upscaler (ApplyGrainIntermediate, film_grain.ps_5_0.hlsl).
  o0.xyz = renodx::draw::RenderIntermediatePass(hdr);
}
