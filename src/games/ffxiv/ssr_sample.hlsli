#ifndef SRC_GAMES_FFXIV_SSR_SAMPLE_HLSLI_
#define SRC_GAMES_FFXIV_SSR_SAMPLE_HLSLI_

// Screen space reflections in the background composite (Composite_0x3ED01E99): composite.hpp binds
// the pyramid (premultiplied color, confidence; 6 mips) at t21, the blur level per pixel at t22.
// Unbound (SSR off, or a composite of another size) both read 0: no reflection.
#include "./shared.h"

Texture2D<float4> ssr_pyramid : register(t21);
Texture2D<float> ssr_blur : register(t22);
SamplerState ssr_sampler : register(s10);  // linear, clamped (composite.hpp)

// Reflection at a full res pixel: rgb = linear color (composite units), a = confidence.
float4 SsrSample(int2 pixel) {
  uint width, height, levels;
  ssr_pyramid.GetDimensions(0u, width, height, levels);
  if (levels == 0u || any(uint2(pixel) >= uint2(width, height))) return 0.f;
  const float level = min(ssr_blur.Load(int3(pixel, 0)), float(levels - 1u));
  const float4 premultiplied = ssr_pyramid.SampleLevel(ssr_sampler, (float2(pixel) + 0.5f) / float2(width, height), level);
  if (premultiplied.a <= 1e-4f) return 0.f;
  return float4(premultiplied.rgb / premultiplied.a, saturate(premultiplied.a));
}

#endif  // SRC_GAMES_FFXIV_SSR_SAMPLE_HLSLI_
