#ifndef SRC_GAMES_FFXIV_SSR_SAMPLE_HLSLI_
#define SRC_GAMES_FFXIV_SSR_SAMPLE_HLSLI_

// Screen space reflections in the background composite (Composite_0x3ED01E99): ssr.hpp binds the
// pyramid (premultiplied color, confidence; 6 mips) at t21 and the blur level per pixel at t22.
// Unbound (SSR off, or a composite of another size) both read 0: no reflection.
#include "./shared.h"

Texture2D<float4> ssr_pyramid : register(t21);
Texture2D<float> ssr_blur : register(t22);

// Bilinear, mip by mip with Load (no sampler of the composite is known to be linear and clamped).
float4 SsrLoadBilinear(int2 pixel, uint mip) {
  uint width, height, levels;
  ssr_pyramid.GetDimensions(mip, width, height, levels);
  const float2 position = (float2(pixel) + 0.5f) / float(1u << mip) - 0.5f;
  const int2 base = int2(floor(position));
  const float2 f = position - float2(base);
  const int2 last = int2(width, height) - 1;
  const float4 a = ssr_pyramid.Load(int3(clamp(base, 0, last), mip));
  const float4 b = ssr_pyramid.Load(int3(clamp(base + int2(1, 0), 0, last), mip));
  const float4 c = ssr_pyramid.Load(int3(clamp(base + int2(0, 1), 0, last), mip));
  const float4 d = ssr_pyramid.Load(int3(clamp(base + int2(1, 1), 0, last), mip));
  return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

// Reflection at a full res pixel: rgb = linear color (composite units), a = confidence.
float4 SsrSample(int2 pixel) {
  uint width, height, levels;
  ssr_pyramid.GetDimensions(0u, width, height, levels);
  if (levels == 0u || any(uint2(pixel) >= uint2(width, height))) return 0.f;
  const float level = min(ssr_blur.Load(int3(pixel, 0)), float(levels - 1u));
  float4 premultiplied;
  if (level <= 0.f) {
    // Sharp, or no hit here (misses and rough surfaces write level 0): one texel.
    premultiplied = ssr_pyramid.Load(int3(pixel, 0));
  } else {
    const uint low = uint(level);
    const uint high = min(low + 1u, levels - 1u);
    premultiplied = lerp(SsrLoadBilinear(pixel, low), SsrLoadBilinear(pixel, high), level - float(low));
  }
  if (premultiplied.a <= 1e-4f) return 0.f;
  return float4(premultiplied.rgb / premultiplied.a, saturate(premultiplied.a));
}

#endif  // SRC_GAMES_FFXIV_SSR_SAMPLE_HLSLI_
