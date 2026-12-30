#ifndef SRC_GAMES_FFXIV_COMMON_HLSLI_
#define SRC_GAMES_FFXIV_COMMON_HLSLI_

// FFXIV post chain (DX11, all intermediates FP16):
//   0x85E777EF  tone map: exposure, gamma 2.0 decode, luminance LUT (1024x1), sqrt encode
//   0xF8F57F0A  saturate copy  <- the only real SDR clip of the game
//   0x1F264D17  per-channel 1D LUT (256x1) + color filter matrices + dark filter, LUT blend
//   ...         AA / vignette / UI, all in the encoded (display 2.2) domain
//   0xF6E81A1B  in-game gamma + optional 3D filter LUT
//
// Mod chain:
//   0x85E777EF  vanilla luminance LUT kept unclamped (extended vanilla), PsychoV, RenoDRT or Prism display map
//   0xF8F57F0A  clip removed
//   0x1F264D17  SDR LUT bridge (gamut compress + max-channel Neutwo into 0-1, vanilla LUT,
//               undo), film grain, RenderIntermediatePass (game/UI brightness split)
//   proxy       SwapChainPass -> HDR10

#include "./shared.h"
#include "../../shaders/tonemap/psychov/psychov39.hlsl"
#include "./tonemap/prism.hlsl"

static const float TONE_MAP_TYPE_VANILLA = 0.f;
static const float TONE_MAP_TYPE_NONE = 1.f;
static const float TONE_MAP_TYPE_PSYCHOV = 2.f;
static const float TONE_MAP_TYPE_RENODRT = 3.f;  // = renodx::draw::TONE_MAP_TYPE_RENO_DRT (BuildConfig)
static const float TONE_MAP_TYPE_PRISM = 4.f;

// fxc may fold isnan() away, check the exponent bits instead.
bool IsFiniteColor(float3 color) {
  uint3 exponent = asuint(color) & 0x7F800000u;
  return all(exponent != 0x7F800000u);
}

float3 SanitizeColor(float3 color, float3 fallback) {
  return IsFiniteColor(color) ? color : fallback;
}

// Encoded game value <-> display linear (the game is graded for a 2.2 display).
float3 DecodeGame(float3 encoded) {
  return renodx::color::gamma::DecodeSafe(encoded, 2.2f);
}

float3 EncodeGame(float3 linear_color) {
  return renodx::color::gamma::EncodeSafe(linear_color, 2.2f);
}

float PeakRatio() {
  return RENODX_PEAK_WHITE_NITS / RENODX_DIFFUSE_WHITE_NITS;
}

// FFXIV has no real tone curve: its luminance LUT is a relative tint and the
// SDR look comes from the saturate copy afterwards. So the extended (unclamped)
// vanilla signal is mapped with a neutral 18% anchor and contrast 1 = vanilla.
// PsychoV39 (psychov39.hlsl, by ShortFuse, unchanged):
// - Hue Shift is its hue clip: the hue turns as if the channels clipped at 1, before the tone curve
//   and at the same luminance. Measured in BT.709, the game's own clip (its default AP1 turns blue to
//   purple). hue_shift is the strength for this color, 0 where the game doesn't clip. Done here with
//   PsychoV39's math because it has to come before Saturation: that can turn channels negative, which
//   its own step grows until the luminance jumps (blue lights up to 9 times brighter).
// - It has no saturation control: done here, on the input around its own luminance (Yf), the
//   math PsychoV35 had (per contrast, so contrast alone doesn't add saturation).
// - Highlights, Shadows and Midtones: 1 = neutral, higher = brighter highlights / brighter shadows /
//   more contrast. The factors keep about the range the sliders had with PsychoV35.
float3 ApplyPsychoV(float3 hdr, float hue_shift) {
  float3 clipped = clamp(hdr, 0.f, PeakRatio());
  float3 yf_weights = renodx::color::STOCKMAN_SHARP_LMS_TO_XFYFZF_MAT[1] * renodx::tonemap::psychov::PSYCHO39_WHITE_LMS;
  yf_weights /= yf_weights.x + yf_weights.y + yf_weights.z;
  float3 color = hdr;
  if (hue_shift > 0.f) {
    // The channel in the middle moves to where a soft clip puts it between the other two. It only
    // rises, so the luminance is never scaled up; negative channels stay out of it.
    float3 positive = max(hdr, 0.f);
    float3 soft_clip = positive * rsqrt(1.f + positive * positive);
    float clip_min = min(soft_clip.r, min(soft_clip.g, soft_clip.b));
    float clip_range = max(soft_clip.r, max(soft_clip.g, soft_clip.b)) - clip_min;
    if (clip_range > 1e-12f) {
      float lowest = min(positive.r, min(positive.g, positive.b));
      float highest = max(positive.r, max(positive.g, positive.b));
      float3 shifted = lowest + (soft_clip - clip_min) / clip_range * (highest - lowest);
      shifted = lerp(positive, shifted, hue_shift) + min(hdr, 0.f);
      float yf_in = dot(yf_weights, mul(renodx::tonemap::psychov::PSYCHO39_BT709_TO_LMS_D65, hdr));
      float yf_shifted = dot(yf_weights, mul(renodx::tonemap::psychov::PSYCHO39_BT709_TO_LMS_D65, shifted));
      if (yf_in > 0.f && yf_shifted > 0.f) {
        color = shifted * (yf_in / yf_shifted);
      }
    }
  }
  float saturation = RENODX_TONE_MAP_SATURATION / max(RENODX_TONE_MAP_CONTRAST, 0.01f);
  if (saturation != 1.f) {
    float3 cones = mul(renodx::tonemap::psychov::PSYCHO39_BT709_TO_LMS_D65, color);
    float gray = dot(yf_weights, cones);
    float3 chroma = cones - gray;
    if (saturation > 1.f && gray > 0.f && min(cones.r, min(cones.g, cones.b)) >= 0.f) {
      // Short of the point where a cone gets to 0: there rounding would decide the color.
      float lowest = min(chroma.r, min(chroma.g, chroma.b));
      if (lowest < 0.f) {
        saturation = clamp(saturation, 1.f, max(0.95f * gray / -lowest, 1.f));
      }
    }
    color = gray + saturation * (color - gray);
  }
  float3 mapped = renodx::tonemap::psychov::PsychoV39(
      color, PeakRatio(),
      1, 1.f,  // gamut fit to BT.2020, full
      RENODX_TONE_MAP_CONTRAST, 1.f,
      RENODX_TONE_MAP_EXPOSURE, RENODX_TONE_MAP_FLARE,
      exp2(2.f * (RENODX_TONE_MAP_HIGHLIGHTS - 1.f)) - 1.f,
      exp2(1.f - RENODX_TONE_MAP_SHADOWS) - 1.f,
      exp2(CUSTOM_PSYCHOV_MIDTONES - 1.f) - 1.f,
      CUSTOM_PSYCHOV_BLEACH);  // hue clip off, see above
  return SanitizeColor(mapped, clipped);
}

// RenoDRT through RenoDX's ToneMapPass: settings from shared.h via BuildConfig, which reads the
// tone mapper type 3 as RenoDRT. Mid gray 0.18 stays at 0.18 of game white (18 nits per 100),
// the same neutral anchor as PsychoV. The SDR LUT bridge afterwards is the same for both.
float3 ApplyRenoDRT(float3 hdr) {
  float3 clipped = clamp(hdr, 0.f, PeakRatio());
  return SanitizeColor(renodx::draw::ToneMapPass(hdr), clipped);
}

// Prism 1.1.1 by Jon (tonemap/prism.hlsl, MIT, unchanged but for the include paths so updates drop
// in): 3-matrix midpoint attenuation (low / mid / high inset; outset and XYZ Y weights derived in
// CreateResolved), tonal grading and a C-infinity shoulder per channel in its own basis, then
// chroma grading, the gamut expansion guard and the output gamut clip. All its controls come from
// the menu in Jon's units (1 = neutral, attenuation 0.5 = midpoint), the values of his Prism
// Primary Tool (user_settings.hpp: Prism's own values, ApplyDerivedSettings). Same neutral 18%
// anchor as PsychoV and RenoDRT by default (Anchor In / Out).
// Primaries (setting Prism Primaries):
// - BT.2020: neutral, mid inset = BT.709 -> BT.2020 (Tom, Dec 2026, from Jon's tool on a scene EXR
//   of Solution Nine); low / high derived with mat3Pow(mid, 0.45 / 1.45) as in the tool.
// - High Integration: Jon's primaries for very wide colors (from Prism before 1.0, suggested by Jon
//   for FFXIV; low / high derived with mat3Pow(mid, 0.45 / 1.45)).
// - Prism Default: Prism 1.1.1's defaults (BT.709 target, filmic hue flight, 3-matrix attenuation).
// - Custom 1 / 2: matrices pasted from the tool's Copy HLSL (prism_custom.hpp; BT.2020 until a
//   valid paste).
#define PRISM_FFXIV_INSET_LOW float3x3( \
  0.805873686f, 0.171900289f, 0.022226028f, \
  0.036179180f, 0.958922671f, 0.004898149f, \
  0.007595170f, 0.041052261f, 0.951352562f)
#define PRISM_FFXIV_INSET_MID float3x3( \
  0.627403899f, 0.329283040f, 0.043313066f, \
  0.069097289f, 0.919540395f, 0.011362316f, \
  0.016391439f, 0.088013307f, 0.895595239f)
#define PRISM_FFXIV_INSET_HIGH float3x3( \
  0.517850453f, 0.425385983f, 0.056763570f, \
  0.089038203f, 0.894112424f, 0.016849372f, \
  0.023195877f, 0.123981858f, 0.852822244f)
#define PRISM_HIGH_INTEGRATION_INSET_LOW float3x3( \
  0.748448608f, 0.218003001f, 0.033548392f, \
  0.079823726f, 0.845369489f, 0.074806784f, \
  0.046840931f, 0.088291950f, 0.864867113f)
#define PRISM_HIGH_INTEGRATION_INSET_MID float3x3( \
  0.549737516f, 0.371638297f, 0.078624190f, \
  0.139220197f, 0.719788111f, 0.140991690f, \
  0.089362351f, 0.175562933f, 0.735074705f)
#define PRISM_HIGH_INTEGRATION_INSET_HIGH float3x3( \
  0.444798663f, 0.440957989f, 0.114243352f, \
  0.168259514f, 0.651285760f, 0.180454723f, \
  0.115328798f, 0.232797987f, 0.651873200f)

float3 ApplyPrism(float3 hdr) {
  float3 clipped = clamp(hdr, 0.f, PeakRatio());
  float3x3 inset_low = PRISM_FFXIV_INSET_LOW;
  float3x3 inset_mid = PRISM_FFXIV_INSET_MID;
  float3x3 inset_high = PRISM_FFXIV_INSET_HIGH;
  if (CUSTOM_PRISM_PRIMARIES == 1.f) {
    inset_low = PRISM_HIGH_INTEGRATION_INSET_LOW;
    inset_mid = PRISM_HIGH_INTEGRATION_INSET_MID;
    inset_high = PRISM_HIGH_INTEGRATION_INSET_HIGH;
  } else if (CUSTOM_PRISM_PRIMARIES == 2.f) {
    inset_low = PRISM_DEFAULT_INSET_LOW;
    inset_mid = PRISM_DEFAULT_INSET_MID;
    inset_high = PRISM_DEFAULT_INSET_HIGH;
  } else if (CUSTOM_PRISM_PRIMARIES >= 3.f && CUSTOM_PRISM_CUSTOM_VALID != 0.f) {
    inset_low = CUSTOM_PRISM_MATRIX(custom_prism_inset_low);
    inset_mid = CUSTOM_PRISM_MATRIX(custom_prism_inset_mid);
    inset_high = CUSTOM_PRISM_MATRIX(custom_prism_inset_high);
  }
  // The shared tone map fields hold Prism's own values while it is selected (ApplyDerivedSettings);
  // RENODX_TONE_MAP_BLOWOUT carries Prism's Attenuation (0..1, 0.5 = midpoint) and the output gamut
  // arrives resolved (Auto: Display P3 for HDR, BT.709 for SDR).
  renodx::tonemap::prism::Config config = renodx::tonemap::prism::config::CreateResolved(
      PeakRatio(), CUSTOM_PRISM_ANCHOR_IN, CUSTOM_PRISM_ANCHOR_OUT, inset_low, inset_mid, inset_high,
      CUSTOM_PRISM_COMPRESSION, int(CUSTOM_PRISM_CONTRAST_FUNCTION),
      RENODX_TONE_MAP_HIGHLIGHTS, RENODX_TONE_MAP_SHADOWS, RENODX_TONE_MAP_CONTRAST, RENODX_TONE_MAP_SATURATION,
      RENODX_TONE_MAP_HIGHLIGHT_SATURATION, RENODX_TONE_MAP_BLOWOUT, RENODX_TONE_MAP_FLARE,
      CUSTOM_PRISM_HIGHLIGHT_DEFINITION, CUSTOM_PRISM_SHADOW_SOFTNESS, RENODX_RENO_DRT_WHITE_CLIP,
      int(CUSTOM_PRISM_SHOULDER), int(CUSTOM_PRISM_OUTPUT_GAMUT), CUSTOM_PRISM_GAMUT_GUARD != 0.f,
      int(CUSTOM_PRISM_INPUT_GAMUT));
  return SanitizeColor(renodx::tonemap::prism::BT709(hdr * RENODX_TONE_MAP_EXPOSURE, config), clipped);
}

// SDR LUT bridge: brings an HDR color into 0-1 for the vanilla SDR LUTs and back.
struct SdrBridge {
  float3 adaptive_state_lms;
  float gamut_scale;
  float channel_scale;
};

float3 BridgeToSdr(float3 hdr, float clip, out SdrBridge bridge) {
  bridge.adaptive_state_lms = renodx::color::lms::from::BT709(1.f.xxx);
  bridge.gamut_scale = renodx::color::gamut::ComputeGamutCompressionScaleBT709AdaptiveD65(
      hdr, bridge.adaptive_state_lms, 1.f);
  float3 compressed = renodx::color::gamut::GamutCompressBT709AdaptiveD65(
      hdr, bridge.adaptive_state_lms, bridge.gamut_scale);
  bridge.channel_scale = renodx::tonemap::neutwo::ComputeMaxChannelScale(compressed, 1.f, max(clip, 1.f));
  return saturate(compressed * bridge.channel_scale);
}

float3 BridgeFromSdr(float3 sdr, SdrBridge bridge, float3 fallback) {
  float3 restored = renodx::math::DivideSafe(sdr, bridge.channel_scale.xxx, sdr);
  restored = renodx::color::gamut::GamutDecompressBT709AdaptiveD65(
      restored, bridge.adaptive_state_lms, bridge.gamut_scale);
  return SanitizeColor(restored, fallback);
}

// RenoDX perceptual film grain, game image only (UI is drawn later).
// uv: texture coordinates (0-1). The grain hash is sin() based; pixel positions (thousands) push it
// out of the range GPUs compute sin() precisely in, which shows as diagonal stripes.
float3 ApplyGrain(float3 linear_color, float2 uv) {
  if (CUSTOM_FILM_GRAIN == 0.f) return linear_color;
  return renodx::effects::ApplyFilmGrain(linear_color, uv, CUSTOM_RANDOM, CUSTOM_FILM_GRAIN * 0.03f, 1.f);
}

// Film grain on the game's image in the back buffer (intermediate encoding), after the upscaler:
// in the tone map pass DLSS accumulated the grain over frames (smeared, ghosting). Applied in the
// tone map's linear scale, so it looks the same.
float3 ApplyGrainIntermediate(float3 intermediate, float2 uv) {
  if (CUSTOM_FILM_GRAIN == 0.f) return intermediate;
  return renodx::draw::RenderIntermediatePass(ApplyGrain(renodx::draw::InvertIntermediatePass(intermediate), uv));
}

#endif  // SRC_GAMES_FFXIV_COMMON_HLSLI_
