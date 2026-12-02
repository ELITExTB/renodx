#ifndef SRC_GAMES_FFXIV_VFX_HLSLI_
#define SRC_GAMES_FFXIV_VFX_HLSLI_

#include "./shared.h"

// VFX particles clamp their premultiplied color to [0, 1] per channel before blending into the HDR
// scene target, which bleaches saturated colors (orange fire turns yellow white). The colors are
// authored far above 1 and rely on that clamp: without any limit the whole particle quad shows.
// So the limit stays, but on the brightest channel (keeps the hue), at CUSTOM_VFX_HEADROOM.
float3 LimitVfxColor(float3 color) {
  if (CUSTOM_VFX_HEADROOM <= 0.f) return saturate(color);
  float peak = max(color.r, max(color.g, color.b));
  return color * min(1.f, CUSTOM_VFX_HEADROOM / max(peak, 1e-6f));
}

#endif  // SRC_GAMES_FFXIV_VFX_HLSLI_
