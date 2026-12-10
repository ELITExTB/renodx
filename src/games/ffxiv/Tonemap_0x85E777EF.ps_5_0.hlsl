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
  // channels (purple neon -> pink). Hue Shift blends the HDR color towards that clipped look in
  // OKLab: hue and saturation (chroma per lightness) from the clipped color, lightness from HDR.
  // Taking the clipped hue alone with the HDR chroma was wrong where the clip goes pale: bright
  // blonde hair clips to R = G, which vanilla shows as pale cream (the grading LUT even tints it
  // slightly green), but with the full HDR chroma it turned saturated lime.
  // Where the clip went (nearly) white, its hue carries no information and full strength would
  // turn colored light cores grey: the shift fades out below an OKLab chroma of 0.1 of the clipped
  // color (0 - 1 range, saturated colors are 0.15 - 0.3).
  // PsychoV desaturates bright colors on its way to the peak (cone response), RenoDRT keeps them
  // (highlight saturation). With the vanilla saturation as input that turned clipped neon nearly
  // white under PsychoV. So for PsychoV the saturation (chroma per lightness) of the shifted color
  // is restored after the tone map, as far as the game clips the color (0 unclipped, full from
  // twice the clip point): PsychoV's look stays for everything vanilla shows unclipped.
  float restore_strength = 0.f;
  float shifted_saturation = 0.f;
  float2 shifted_direction = 0.f;
  if (CUSTOM_HUE_SHIFT > 0.f) {
    float3 vanilla = DecodeGame(saturate(encoded));
    float3 vanilla_lab = renodx::color::oklab::from::BT709(vanilla);
    float3 hdr_lab = renodx::color::oklab::from::BT709(hdr);
    float hue_strength = CUSTOM_HUE_SHIFT * saturate(length(vanilla_lab.yz) * 10.f);
    float2 vanilla_ab = vanilla_lab.yz * renodx::math::DivideSafe(hdr_lab.x, vanilla_lab.x, 1.f);
    hdr_lab.yz = lerp(hdr_lab.yz, vanilla_ab, hue_strength);
    shifted_saturation = renodx::math::DivideSafe(length(hdr_lab.yz), hdr_lab.x, 0.f);
    shifted_direction = hdr_lab.yz * renodx::math::DivideSafe(1.f, length(hdr_lab.yz), 0.f);
    restore_strength = hue_strength * saturate(max(hdr.r, max(hdr.g, hdr.b)) - 1.f);
    hdr = renodx::color::bt709::clamp::AP1(renodx::color::bt709::from::OkLab(hdr_lab));
  }
  if (RENODX_TONE_MAP_TYPE == TONE_MAP_TYPE_PSYCHOV) {
    hdr = ApplyPsychoV(hdr);
    if (restore_strength > 0.f) {
      float3 mapped_lab = renodx::color::oklab::from::BT709(hdr);
      float chroma = length(mapped_lab.yz);
      float mapped_saturation = renodx::math::DivideSafe(chroma, mapped_lab.x, 0.f);
      // Only back up to the shifted saturation, never beyond, and never desaturate further.
      float target = lerp(mapped_saturation, max(mapped_saturation, shifted_saturation), restore_strength);
      // PsychoV also turns bright purples towards blue: the hue of the shifted color comes back too.
      float2 mapped_direction = mapped_lab.yz * renodx::math::DivideSafe(1.f, chroma, 0.f);
      float2 direction = lerp(mapped_direction, shifted_direction, restore_strength);
      direction *= renodx::math::DivideSafe(1.f, length(direction), 0.f);
      mapped_lab.yz = direction * (target * mapped_lab.x);
      float3 restored = renodx::color::bt709::clamp::AP1(renodx::color::bt709::from::OkLab(mapped_lab));
      // More saturation at the same lightness raises the strongest channel: keep it under the peak.
      float strongest = max(restored.r, max(restored.g, restored.b));
      if (strongest > PeakRatio()) restored *= PeakRatio() / strongest;
      hdr = SanitizeColor(restored, hdr);
    }
  } else if (RENODX_TONE_MAP_TYPE == TONE_MAP_TYPE_RENODRT) {
    hdr = ApplyRenoDRT(hdr);
  } else {
    hdr *= RENODX_TONE_MAP_EXPOSURE;
  }
  // Film grain: after the upscaler (ApplyGrainIntermediate, film_grain.ps_5_0.hlsl).
  o0.xyz = renodx::draw::RenderIntermediatePass(hdr);
}
