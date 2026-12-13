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
// At grazing angles a glossy lobe narrows across the view and stretches along the surface (a lamp
// on a wet street becomes a long streak); the pyramid blurs alike in all directions, so there the
// footprint is elongated with 5 taps along the surface's in-plane direction (its view space normal
// projected to the screen: vertical on floors, horizontal on side walls). No depth weights: the
// taps can bleed a little across edges.
float4 SsrSample(int2 pixel, float3 view_normal, float n_dot_v, float roughness) {
  uint width, height, levels;
  ssr_pyramid.GetDimensions(0u, width, height, levels);
  if (levels == 0u || any(uint2(pixel) >= uint2(width, height))) return 0.f;
  const float level = min(ssr_blur.Load(int3(pixel, 0)), float(levels - 1u));
  const float2 uv = (float2(pixel) + 0.5f) / float2(width, height);
  float4 premultiplied = ssr_pyramid.SampleLevel(ssr_sampler, uv, level);

  const float2 axis = float2(view_normal.x, -view_normal.y);
  const float axis_length = length(axis);
  const float graze = saturate(1.f - abs(n_dot_v) * 2.5f);  // below about 24 degrees
  const float stretch_pixels = graze * roughness * roughness * 120.f;
  [branch] if (axis_length > 1e-3f && stretch_pixels > 1.5f && CUSTOM_SSR_DEBUG < 2.f) {
    const float2 step_uv = axis / axis_length * stretch_pixels / float2(width, height);
    const float stretch_level = max(level, 1.f);
    premultiplied = 0.30f * ssr_pyramid.SampleLevel(ssr_sampler, uv, stretch_level)
                    + 0.22f * ssr_pyramid.SampleLevel(ssr_sampler, uv + step_uv * 0.5f, stretch_level)
                    + 0.22f * ssr_pyramid.SampleLevel(ssr_sampler, uv - step_uv * 0.5f, stretch_level)
                    + 0.13f * ssr_pyramid.SampleLevel(ssr_sampler, uv + step_uv, stretch_level)
                    + 0.13f * ssr_pyramid.SampleLevel(ssr_sampler, uv - step_uv, stretch_level);
  }
  if (premultiplied.a <= 1e-4f) return 0.f;
  return float4(premultiplied.rgb / premultiplied.a, saturate(premultiplied.a));
}

#endif  // SRC_GAMES_FFXIV_SSR_SAMPLE_HLSLI_
