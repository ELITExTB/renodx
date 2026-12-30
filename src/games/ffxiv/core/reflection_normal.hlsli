#ifndef SRC_GAMES_FFXIV_REFLECTION_NORMAL_HLSLI_
#define SRC_GAMES_FFXIV_REFLECTION_NORMAL_HLSLI_

// The game's own SSR (0x9BDF8B36) reflects with G-buffer 4's normal where G-buffer 4 holds no emissive
// (.w <= 0) and G-buffer 1 no specular color (.x < 1): there it is a second, smoother normal (the composite
// lights with G-buffer 0's, wood grain and all).
bool HasReflectionNormal(float4 gbuffer1, float4 gbuffer4) {
  return gbuffer4.w <= 0.f && gbuffer1.x < 1.f
         && dot(gbuffer4.xyz, gbuffer4.xyz) > 0.01f  // not cleared
         && any(abs(gbuffer4.xyz - 0.5f) > 0.01f);   // not a zero normal
}

#endif  // SRC_GAMES_FFXIV_REFLECTION_NORMAL_HLSLI_
