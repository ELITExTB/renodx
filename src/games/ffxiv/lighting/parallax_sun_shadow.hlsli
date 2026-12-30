#ifndef SRC_GAMES_FFXIV_LIGHTING_PARALLAX_SUN_SHADOW_HLSLI_
#define SRC_GAMES_FFXIV_LIGHTING_PARALLAX_SUN_SHADOW_HLSLI_
// Sun shadows inside the parallax relief (materials/parallax_shadow.hlsli), read by the sun shaders.

#include "../materials/parallax_shadow.hlsli"

Texture2D<float4> parallax_gbuffer3 : register(t25);  // bound by parallax.hpp, null: no shadows

// For the shadow visibility before the game squares it (as ScreenSpaceShadow), hence the root.
float ParallaxSunVisibility(float2 pixel) {
  [branch]
  if (CUSTOM_PARALLAX_SHADOW <= 0.f) return 1.f;
  const float shadow = DecodeParallaxShadow(parallax_gbuffer3.Load(int3(pixel, 0)).z).y;
  return sqrt(1.f - shadow * CUSTOM_PARALLAX_SHADOW);
}

#endif  // SRC_GAMES_FFXIV_LIGHTING_PARALLAX_SUN_SHADOW_HLSLI_
