// Tone map pass: exposure, gamma 2.0 decode, luminance driven tint LUT (1024x1), sqrt encode.
// Vanilla relies on the saturate copy (0xF8F57F0A) afterwards for the SDR clip.
#include "../common.hlsli"
#include "../materials/puddles_debug.hlsli"
#include "../postprocess/motion_blur.hlsli"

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
Texture2D<float4> sAODebugT : register(t10);  // bound by the addon for the AO / bent normal debug view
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
      float4 ao_sample = sAODebugT.Load(int3(ao_pixel, 0));
      float3 debug_rgb = (CUSTOM_AO_DEBUG == 2.f ? saturate(ao_sample.rgb) : saturate(ao_sample.x).xxx);
      o0 = float4(renodx::draw::RenderIntermediatePass(DecodeGame(debug_rgb)), r0.w);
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
  if (CUSTOM_PUDDLE_DEBUG != 0.f) {
    uint2 screen_size;
    sInputT.GetDimensions(screen_size.x, screen_size.y);
    float3 debug_rgb;
    if (PuddleDebugView(v0.xy, screen_size, debug_rgb)) {
      o0 = float4(renodx::draw::RenderIntermediatePass(DecodeGame(debug_rgb)), r0.w);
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
  // Scene EXR capture (scene_capture.hpp): for one draw, write what the tone mappers get.
  if (CUSTOM_SCENE_CAPTURE != 0.f) {
    o0 = float4(DecodeGame(encoded), 1.f);
    return;
  }
  if (RENODX_TONE_MAP_TYPE == TONE_MAP_TYPE_VANILLA) {
    // Vanilla clips in the saturate copy 0xF8F57F0A; clip here, before the brightness scale.
    o0.xyz = renodx::draw::RenderIntermediatePass(DecodeGame(saturate(encoded)));
    return;
  }

  float3 hdr = DecodeGame(encoded);
  // Vanilla clips every channel at 1, which turns bright saturated lights towards the strongest
  // channels and towards white (purple neon -> pale pink). Hue Shift takes that look into HDR
  // where the game clips: after the tone mapper, hue and saturation (OKLab chroma per lightness)
  // are blended towards the clipped vanilla color (see Hue Shift White), brightness below. The
  // blend follows how far the strongest channel goes past the clip (0 at 1, full from 1.5), so
  // unclipped colors (skin, most of the scene) keep the tone mapper's look. Hue and saturation go
  // together: the clip's hue alone with the HDR chroma turned clipped blonde hair lime (v2).
  // v3 (hue towards a per channel Uncharted 2 curve, saturation untouched) measured in HDR
  // screenshots (Dec 2026, neon): vanilla 313 deg / saturation 0.17, PsychoV 301 deg / 0.24,
  // RenoDRT 302 deg / 0.39: too blue and too saturated.
  float3 vanilla = 0.f;
  float clip_amount = 0.f;
  // None stays the untouched game signal (a reference for measuring), so no Hue Shift there.
  if (CUSTOM_HUE_SHIFT > 0.f && RENODX_TONE_MAP_TYPE != TONE_MAP_TYPE_NONE) {
    // The clip of the light brought down to at most Hue Shift White times over the clip: a light
    // far over it (neon cores) clips to plain white in vanilla; lower down only its strongest
    // channels clip, which keeps a tint (purple neon: pink instead of white).
    float strongest_in = max(hdr.r, max(hdr.g, hdr.b));
    vanilla = saturate(hdr * min(1.f, renodx::math::DivideSafe(CUSTOM_HUE_SHIFT_WHITE, strongest_in, 1.f)));
    clip_amount = CUSTOM_HUE_SHIFT * saturate((strongest_in - 1.f) * 2.f);
  }
  if (RENODX_TONE_MAP_TYPE == TONE_MAP_TYPE_PSYCHOV) {
    // Does the hue shift itself, before its tone curve.
    hdr = ApplyPsychoV(hdr, clip_amount);
    clip_amount = 0.f;
  } else if (RENODX_TONE_MAP_TYPE == TONE_MAP_TYPE_RENODRT) {
    hdr = ApplyRenoDRT(hdr);
  } else if (RENODX_TONE_MAP_TYPE == TONE_MAP_TYPE_PRISM) {
    hdr = ApplyPrism(hdr);
  } else {
    hdr *= RENODX_TONE_MAP_EXPOSURE;
  }
  if (clip_amount > 0.f) {
    float3 mapped_lab = renodx::color::oklab::from::BT709(hdr);
    float3 vanilla_lab = renodx::color::oklab::from::BT709(vanilla);
    float mapped_saturation = renodx::math::DivideSafe(length(mapped_lab.yz), mapped_lab.x, 0.f);
    float2 vanilla_ab = vanilla_lab.yz * renodx::math::DivideSafe(mapped_lab.x, vanilla_lab.x, 0.f);
    mapped_lab.yz = lerp(mapped_lab.yz, vanilla_ab, clip_amount);
    // Brightness: the tone mapper's OKLab lightness, raised for the saturation lost. Saturated
    // colors (blue, purple) look brighter than their luminance (Helmholtz-Kohlrausch), so a paled
    // light at the same lightness looked dimmer than its own color: brightness ~ L (1 + k s),
    // s = chroma / lightness, kept. Until 1.13 the strongest channel was kept instead, which made
    // purple neon white at its blue channel's level: 4x the luminance (PsychoV, peak 10000:
    // 1650 -> 7060 nits). Never above the tone mapper's strongest channel (in BT.709: no extra peak
    // cap, a wide gamut color's BT.709 channel may lie above the peak). Only for a positive
    // lightness: at L <= 0 (out of gamut output) the saturations turn negative and the factor could
    // flip sign or divide by 0.
    if (mapped_lab.x > 1e-5f) {
      float shifted_saturation = length(mapped_lab.yz) / mapped_lab.x;
      mapped_lab *= (1.f + CUSTOM_HUE_SHIFT_BRIGHTNESS * mapped_saturation)
                    / (1.f + CUSTOM_HUE_SHIFT_BRIGHTNESS * shifted_saturation);
    }
    float3 shifted = renodx::color::bt709::clamp::AP1(renodx::color::bt709::from::OkLab(mapped_lab));
    float limit = max(max(hdr.r, max(hdr.g, hdr.b)), 0.f);
    float strongest = max(shifted.r, max(shifted.g, shifted.b));
    if (strongest > limit && strongest > 0.f) {
      shifted *= limit / strongest;
    }
    hdr = SanitizeColor(shifted, hdr);
  }
  // Film grain: after the upscaler (ApplyGrainIntermediate, film_grain.ps_5_0.hlsl).
  o0.xyz = renodx::draw::RenderIntermediatePass(hdr);
}
