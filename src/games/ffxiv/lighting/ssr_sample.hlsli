#ifndef SRC_GAMES_FFXIV_SSR_SAMPLE_HLSLI_
#define SRC_GAMES_FFXIV_SSR_SAMPLE_HLSLI_

// Screen space reflections in the background composite (Composite_0x3ED01E99): composite.hpp binds
// the finished reflection (ssr_blur_b: premultiplied color, confidence; full res) at t21.
// Unbound (SSR off, or a composite of another size) it reads 0: no reflection. Tiles without a
// reflection (t22, 8x8 pixels per texel) aren't written by the passes: no reflection either. The
// roughness is already in the rays (GGX VNDF), their resolve and the blur, nothing is blurred here.
#include "../shared.h"

Texture2D<float4> ssr_result : register(t21);
Texture2D<uint> ssr_tiles : register(t22);

// Reflection at a full res pixel: rgb = linear color (composite units), a = confidence.
float4 SsrSample(int2 pixel) {
  uint width, height;
  ssr_result.GetDimensions(width, height);
  if (width == 0u || any(uint2(pixel) >= uint2(width, height))) return 0.f;
  if (ssr_tiles.Load(int3(uint2(pixel) >> 3u, 0)) == 0u) return 0.f;
  const float4 premultiplied = ssr_result.Load(int3(pixel, 0));
  if (premultiplied.a <= 1e-4f) return 0.f;
  return float4(premultiplied.rgb / premultiplied.a, saturate(premultiplied.a));
}

#endif  // SRC_GAMES_FFXIV_SSR_SAMPLE_HLSLI_
