// Eye adaptation (1x1, ping-pong): exposure = key / adapted scene luminance, clamped per area to
// [cAdaptLumParam.x, .y]; .z = adaptation rate per frame (>= 1: no history), .w = key. The game
// reads the target back for the tone map (cCommonTexParam.y); bloom and VFX sample it too.
// Eye Adaptation < 100 % damps the exposure towards the area's minimum:
//   exposure' = min * (exposure / min)^strength
// so dark views (a night sky filling the screen) no longer lift the whole image; bright views sit
// at the minimum in vanilla anyway. The previous frame's value is undone first (with the setting it
// was damped with), so the adaptation itself runs as in vanilla.
// Tom (Dec 16): at 0 the exposure stays at 1.00x day and night (the minimum is 1.0 where tested).
#include "../shared.h"

cbuffer cAdaptLumParam : register(b0) {
  float4 cAdaptLumParam : packoffset(c0);
}

SamplerState sToneMap_S : register(s0);
SamplerState sAdaptedLum_S : register(s1);
Texture2D<float4> sToneMap_T : register(t0);
Texture2D<float4> sAdaptedLum_T : register(t1);

float4 main(float4 v0 : SV_POSITION0, float2 v1 : TEXCOORD0) : SV_TARGET0 {
  float exposure_min = max(cAdaptLumParam.x, 0.001f);

  // The previous frame's value was damped with that frame's setting (CUSTOM_EYE_ADAPTATION_PREVIOUS,
  // set behind each adaptation draw): undo it with that one, so a setting change (slider, preset,
  // hotkey) doesn't misread the history (^100 of an undamped 3.0 overflowed and spiked to max).
  // Vanilla's history always lies in [min, max]; the clamp also catches a min that changed.
  float previous = max(0.001f, sAdaptedLum_T.Sample(sAdaptedLum_S, float2(0.5f, 0.5f)).x);
  if (CUSTOM_EYE_ADAPTATION_PREVIOUS < 1.f && cAdaptLumParam.z < 1.f) {
    float previous_strength = max(CUSTOM_EYE_ADAPTATION_PREVIOUS, 0.01f);
    previous = clamp(exposure_min * pow(max(previous / exposure_min, 1e-6f), 1.f / previous_strength),
                     cAdaptLumParam.x, cAdaptLumParam.y);
    previous = max(0.001f, previous);
  }
  float previous_luminance = cAdaptLumParam.w / (cAdaptLumParam.z < 1.f ? previous : 1.f);
  float scene_luminance = sToneMap_T.Sample(sToneMap_S, float2(0.5f, 0.5f)).x;
  float luminance = max(0.001f, (scene_luminance - previous_luminance) * cAdaptLumParam.z + previous_luminance);
  float exposure = min(max(cAdaptLumParam.w / luminance, cAdaptLumParam.x), cAdaptLumParam.y);

  if (CUSTOM_EYE_ADAPTATION < 1.f) {
    exposure = exposure_min * pow(max(exposure / exposure_min, 1e-6f), max(CUSTOM_EYE_ADAPTATION, 0.01f));
  }
  return float4(exposure.xxx, 1.f);  // R32_FLOAT target: only .x is kept (pupils undo the damping)
}
