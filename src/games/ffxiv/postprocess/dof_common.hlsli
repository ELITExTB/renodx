// Bokeh depth of field (dof.hpp): the game's blur size per pixel, blurred with discs in linear HDR.
// The circle of confusion (coc) is a signed radius in half res pixels: negative in front of the focus, positive
// behind it. The gather is a scatter as gather after Jimenez, "Next Generation Post Processing in Call of Duty:
// Advanced Warfare" (SIGGRAPH 2014): a sample adds to the pixels its own disc reaches.
#ifndef SRC_GAMES_FFXIV_POSTPROCESS_DOF_COMMON_HLSLI_
#define SRC_GAMES_FFXIV_POSTPROCESS_DOF_COMMON_HLSLI_

#include "../shared.h"

#define DOF_NEAR_RADIUS CUSTOM_PASS_0                          // largest radius in front, half res pixels
#define DOF_FAR_RADIUS  CUSTOM_PASS_1                          // behind
#define DOF_SIZE        uint2(CUSTOM_PASS_2, CUSTOM_PASS_3)  // full res pixels drawn, at most the texture's

// The scene target holds square roots of the colors (times a scale that is the same everywhere): the discs are added up
// in linear light. Limit: a half float's square, infinity would spread.
float3 DofDecode(float3 color) {
  color = clamp(color, 0.f, 255.f);
  return color * color;
}

static const uint DOF_TILE = 16u;  // half res pixels
static const float DOF_MIN_COC = 0.5f;  // smaller discs stay sharp

// The closest to the camera of four pixels decides, the others add their color as far as their blur is alike: nothing
// sharp gets into the blur behind it.
float4 DofMerge(float4 samples[4]) {
  const float coc = min(min(samples[0].a, samples[1].a), min(samples[2].a, samples[3].a));
  float3 color = 0.f;
  float weight_sum = 0.f;
  [unroll]
  for (uint i = 0u; i < 4u; ++i) {
    const float weight = saturate(1.f - (samples[i].a - coc) * 0.5f);
    color += samples[i].rgb * weight;
    weight_sum += weight;
  }
  return float4(color / weight_sum, coc);
}

// The same for the background: only of what is behind the focus, so nothing sharp gets into its blur and it reaches up to
// the edge in front of it. Color times alpha, alpha: coc as a share of DOF_FAR_RADIUS (half floats), 0 without any.
float4 DofMergeBackground(float4 samples[4]) {
  static const float NONE = 65536.f;
  [unroll]
  for (uint i = 0u; i < 4u; ++i) {
    samples[i].a = (samples[i].a > DOF_MIN_COC ? samples[i].a : NONE);
  }
  const float4 merged = DofMerge(samples);
  const float alpha = (merged.a < NONE ? merged.a / DOF_FAR_RADIUS : 0.f);
  return float4(merged.rgb * alpha, alpha);
}

#endif  // SRC_GAMES_FFXIV_POSTPROCESS_DOF_COMMON_HLSLI_
