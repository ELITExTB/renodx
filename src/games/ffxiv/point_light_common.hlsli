#ifndef SRC_GAMES_FFXIV_POINT_LIGHT_COMMON_HLSLI_
#define SRC_GAMES_FFXIV_POINT_LIGHT_COMMON_HLSLI_
// Diffuse BRDF for the light pre-pass lights (point, spot, plane). These shaders don't all bind
// the material G-buffers, so the addon pushes them (captured at the sun draw) to t20/t21.
#include "./diffuse_brdf.hlsli"

Texture2D<float4> g_ModGBuffer1T : register(t20);  // y: roughness
Texture2D<float4> g_ModGBuffer2T : register(t21);  // xyz: base color (sqrt encoded)

// Factor for a light's diffuse output: selected BRDF / Lambert. Also used by the wrapped sun
// variants (they read their own G-buffers).
float3 DiffuseBrdfScale(float3 n, float3 pos, float3 l, float roughness, float3 albedo) {
  float n_dot_l = saturate(dot(n, l));
  if (CUSTOM_BRDF_DIFFUSE == 4.f) return 0.f.xxx;
  if (CUSTOM_BRDF_DIFFUSE == 0.f || n_dot_l <= 1e-4f) return 1.f.xxx;
  float3 ratio = DiffuseBrdfFactor(n, pos, l, roughness, albedo, n_dot_l) / n_dot_l;
  // The ratio is only exact if the game's own N.L matches ours. Many light variants differ slightly
  // (light direction, area lights, normal mapping), and near grazing angles a small mismatch made
  // the ratio explode (sparkles on bumpy floors). Limit it and fade it out towards grazing light.
  ratio = clamp(ratio, 0.f, 1.5f);
  return lerp(1.f.xxx, ratio, saturate(n_dot_l / 0.1f));
}

// Point lights: material from the G-buffers pushed to t20/t21.
float3 PointLightBrdfScale(float3 n, float3 pos, float3 l, float2 uv) {
  if (CUSTOM_BRDF_DIFFUSE == 0.f) return 1.f.xxx;  // Lambert: t20/t21 aren't pushed (may hold stale views)
  uint2 size;
  g_ModGBuffer1T.GetDimensions(size.x, size.y);
  if (size.x == 0u) return (CUSTOM_BRDF_DIFFUSE == 4.f ? 0.f : 1.f).xxx;  // not captured (no sun draw yet): vanilla
  int2 p = min(int2(saturate(uv) * float2(size)), int2(size) - 1);
  float3 albedo = g_ModGBuffer2T.Load(int3(p, 0)).xyz;
  return DiffuseBrdfScale(n, pos, l, g_ModGBuffer1T.Load(int3(p, 0)).y, albedo * albedo);
}

#endif  // SRC_GAMES_FFXIV_POINT_LIGHT_COMMON_HLSLI_
