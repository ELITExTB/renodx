#ifndef SRC_GAMES_WHEREWINDSMEET_COMMON_HLSLI_
#define SRC_GAMES_WHEREWINDSMEET_COMMON_HLSLI_

// Where Winds Meet post chain (DX12, SM 6.0, HDR10 output by the game itself):
//   0xBB93DFE8  LUT builder (compute, 32^3, only when settings change): AP1 grade, per channel toe
//               below 1.0, brightness gamma, AP1 -> BT.2020, PQ with 1.0 = 172 nits, BT.2390 EETF
//               towards cHDRWhitePoint (per channel)
//   0x99D89203  tone map: (scene + bloom) * eye adaptation * vignette -> PQ -> LUT -> BT.2020 with
//               1.0 = 172 nits, dither
//   0x9D1E88A3  same with a fixed exposure (cExposureCompensation) instead of eye adaptation
//   ...         FSR/DLSS run on the tone mapped linear signal
//   0xBC56B50B  output: RCAS, ACES fit + inverse round trip, x172 nits, UI (gamma 2.4 x 203 nits x
//   0x39EEABAB  HUD brightness 0.5-2), PQ or scRGB. Variants: RCAS without denoise (0x39EEABAB),
//   0xA18C1332  no RCAS (0xA18C1332), no RCAS with point sampling and two targets (0x2A66734A)
//   0x2A66734A
//
// Mod chain:
//   LUT builder  EETF removed, the LUT holds the graded signal without peak roll-off
//   tone map     Vanilla / Vanilla+ (the game's EETF at Peak Brightness), None, PsychoV (+ Hue Shift
//                towards Vanilla+)
//   output       Vanilla keeps the round trip and 172 / 203 nits; the other types skip the round trip
//                (black crush) and use Game Brightness / UI Brightness

#include "./shared.h"
#include "../../shaders/tonemap/psychov/test35.hlsl"

static const float TONE_MAP_TYPE_VANILLA = 0.f;
static const float TONE_MAP_TYPE_NONE = 1.f;
static const float TONE_MAP_TYPE_VANILLA_PLUS = 2.f;
static const float TONE_MAP_TYPE_PSYCHOV = 3.f;

static const float VANILLA_SCENE_WHITE_NITS = 172.f;
static const float VANILLA_UI_WHITE_NITS = 203.f;

// The game's BT.2390 EETF from the LUT builder: per channel Hermite spline in PQ, source peak
// 10000 nits, knee at 1.5 * target - 0.5.
float3 ApplyVanillaEETF(float3 pq_color, float target_peak_pq) {
  float knee = 1.5f * target_peak_pq - 0.5f;
  if (knee >= 1.f) return pq_color;
  float3 encoded = saturate(pq_color);
  float3 t = (encoded - knee) / (1.f - knee);
  float3 t2 = t * t;
  float3 t3 = t2 * t;
  float3 spline = (2.f * t3 - 3.f * t2 + 1.f) * knee
                  + (t3 - 2.f * t2 + t) * (1.f - knee)
                  + (3.f * t2 - 2.f * t3) * target_peak_pq;
  return select(encoded < knee, encoded, spline);
}

// Tone map pass, after the LUT. graded: BT.2020, 1.0 = vanilla white (172 nits), not clamped above.
// Returns BT.2020 relative to the scene white of the output pass (see ComposeOutput).
// cHDRWhitePoint (the game's peak) is declared in the tone map pass's cbuffer but not filled there
// (the pass doesn't use it): reading it flickers between frames. Vanilla uses Peak Brightness instead.
float3 ApplyToneMap(float3 graded) {
  float peak_pq = renodx::color::pq::Encode(RENODX_PEAK_WHITE_NITS, 1.f);
  if (RENODX_TONE_MAP_TYPE == TONE_MAP_TYPE_VANILLA) {
    float3 pq_color = renodx::color::pq::EncodeSafe(graded, VANILLA_SCENE_WHITE_NITS);
    pq_color = ApplyVanillaEETF(pq_color, min(peak_pq, 0.99f));
    return renodx::color::pq::Decode(pq_color, VANILLA_SCENE_WHITE_NITS);
  }

  float3 hdr = graded * RENODX_TONE_MAP_EXPOSURE;
  if (RENODX_TONE_MAP_TYPE == TONE_MAP_TYPE_NONE) return hdr;

  // Vanilla+ result; also the hue reference of PsychoV's Hue Shift.
  float3 hdr_pq = renodx::color::pq::EncodeSafe(hdr, RENODX_DIFFUSE_WHITE_NITS);
  float3 vanilla_plus = renodx::color::pq::Decode(ApplyVanillaEETF(hdr_pq, peak_pq), RENODX_DIFFUSE_WHITE_NITS);
  if (RENODX_TONE_MAP_TYPE == TONE_MAP_TYPE_VANILLA_PLUS) return vanilla_plus;

  // PsychoV takes extended BT.709 (its transport space) and fits into BT.2020, so the wide gamut
  // colors of the grade survive. The grade already holds the vanilla toe below 1.0, so the neutral
  // 18% anchor keeps the vanilla mid tones.
  float peak_ratio = RENODX_PEAK_WHITE_NITS / RENODX_DIFFUSE_WHITE_NITS;
  float3 bt709 = renodx::color::bt709::from::BT2020(graded);
  float3 mapped = renodx::tonemap::psychov::psychotm_test35(
      bt709, peak_ratio,
      RENODX_TONE_MAP_EXPOSURE, RENODX_TONE_MAP_HIGHLIGHTS, RENODX_TONE_MAP_SHADOWS,
      RENODX_TONE_MAP_CONTRAST, RENODX_TONE_MAP_SATURATION,
      1.f, 100.f, 1.f, 1.f, 0,
      1.f, 0.18f.xxx, 0.18f.xxx,
      1.f, 1);
  // Negative BT.709 channels (wide gamut grade) can turn the cone response into NaN.
  if (!all(isfinite(mapped))) {
    mapped = clamp(bt709 * RENODX_TONE_MAP_EXPOSURE, 0.f, peak_ratio);
  }

  // Hue Shift: the game rolls off each channel on its own, which turns bright saturated lights
  // towards their strongest channels (red-orange sun -> yellow) and white. PsychoV keeps the
  // light's own hue and pales it towards white (sun -> pink). Hue and saturation (OKLab a/b per
  // lightness) are blended towards the Vanilla+ color, the brightness stays PsychoV's. The blend
  // follows how far the strongest channel goes into the game's roll-off (0 below its knee, full
  // at peak), so colors the roll-off doesn't touch keep PsychoV's look.
  float knee_pq = 1.5f * peak_pq - 0.5f;
  float roll_off = saturate((max(hdr_pq.r, max(hdr_pq.g, hdr_pq.b)) - knee_pq) / (peak_pq - knee_pq));
  float hue_shift = CUSTOM_HUE_SHIFT * roll_off;
  if (hue_shift > 0.f) {
    float3 mapped_lab = renodx::color::oklab::from::BT709(mapped);
    float3 vanilla_lab = renodx::color::oklab::from::BT709(renodx::color::bt709::from::BT2020(vanilla_plus));
    float2 vanilla_ab = vanilla_lab.yz * renodx::math::DivideSafe(mapped_lab.x, vanilla_lab.x, 0.f);
    mapped_lab.yz = lerp(mapped_lab.yz, vanilla_ab, hue_shift);
    float3 shifted = max(renodx::color::bt2020::from::BT709(renodx::color::bt709::from::OkLab(mapped_lab)), 0.f);
    // More saturation at the same lightness raises the strongest channel: keep it under the peak.
    float strongest = max(shifted.r, max(shifted.g, shifted.b));
    if (strongest > peak_ratio) shifted *= peak_ratio / strongest;
    if (all(isfinite(shifted))) return shifted;
  }
  return renodx::color::bt2020::from::BT709(mapped);
}

// The output pass's ACES fit followed by a rational fit of its inverse. Nearly neutral, but the
// inverse falls short below about 3 nits (0.01 comes back as 0.006): extra black crush.
float3 ApplyVanillaRoundTrip(float3 color) {
  float3 aces = (color * (2.509999990463257f * color + 0.029999999329447746f))
                / (color * (2.430000066757202f * color + 0.5899999737739563f) + 0.14000000059604645f);
  return (aces * (0.07694999873638153f + aces * (0.1750040054321289f - 0.07434900104999542f * aces)))
         / (0.04553300142288208f + aces * (0.6652340292930603f - 0.6861609816551208f * aces));
}

// Output pass, HDR branch. scene: BT.2020 from the tone map pass (after sharpening), ui: the game's
// UI map (gamma 2.4, premultiplied). output_color_space: 0 = HDR10 (PQ), 1 = scRGB.
float3 ComposeOutput(float3 scene, float4 ui, float hud_brightness, float output_color_space) {
  float scene_white_nits = RENODX_DIFFUSE_WHITE_NITS;
  float ui_white_nits = RENODX_GRAPHICS_WHITE_NITS;
  if (RENODX_TONE_MAP_TYPE == TONE_MAP_TYPE_VANILLA) {
    scene = ApplyVanillaRoundTrip(scene);
    scene_white_nits = VANILLA_SCENE_WHITE_NITS;
    ui_white_nits = clamp(hud_brightness, 0.5f, 2.f) * VANILLA_UI_WHITE_NITS;
  }
  float3 nits = pow(ui.rgb, 2.4f) * ui_white_nits + scene * scene_white_nits * (1.f - ui.a);
  if (output_color_space > 0.5f) {
    return renodx::color::bt709::from::BT2020(nits / 80.f);
  }
  return renodx::color::pq::EncodeSafe(nits, 1.f);
}

#endif  // SRC_GAMES_WHEREWINDSMEET_COMMON_HLSLI_
