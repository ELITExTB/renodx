#ifndef SRC_GAMES_FFXIV_LIGHTING_PARALLAX_SUN_SHADOW_HLSLI_
#define SRC_GAMES_FFXIV_LIGHTING_PARALLAX_SUN_SHADOW_HLSLI_
// Sun shadows inside the parallax relief (materials/parallax_shadow.hlsli), read by the sun shaders. None where
// water or deep snow fills it.

#include "../materials/parallax_shadow.hlsli"
#include "../materials/snow_relief.hlsli"

Texture2D<float4> parallax_gbuffer3 : register(t25);  // bound by parallax.hpp, null: no shadows
Texture2D<float4> parallax_puddles : register(t26);  // puddles_mask, null: none
Texture2D<float4> parallax_snow : register(t27);     // snow_mask, null: none

// For the shadow visibility before the game squares it (as ScreenSpaceShadow), hence the root.
float ParallaxSunVisibility(float2 pixel) {
  [branch]
  if (CUSTOM_PARALLAX_SHADOW <= 0.f) return 1.f;
  const float shadow = DecodeParallax(parallax_gbuffer3.Load(int3(pixel, 0)).z).shadow;
  const float uncovered = (1.f - parallax_puddles.Load(int3(pixel, 0)).x)
                          * (1.f - parallax_snow.Load(int3(pixel, 0)).w * (1.f - SnowRelief(CUSTOM_SNOW_LEVEL)));
  return sqrt(1.f - shadow * uncovered * CUSTOM_PARALLAX_SHADOW);
}

#endif  // SRC_GAMES_FFXIV_LIGHTING_PARALLAX_SUN_SHADOW_HLSLI_
