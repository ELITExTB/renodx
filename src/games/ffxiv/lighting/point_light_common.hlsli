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
  if (CUSTOM_BRDF_DIFFUSE == 0.f) return 1.f.xxx;  // Lambert: no BRDF adjustment
  uint2 size1, size2;
  g_ModGBuffer1T.GetDimensions(size1.x, size1.y);
  g_ModGBuffer2T.GetDimensions(size2.x, size2.y);
  if (size1.x == 0u || size2.x == 0u) return (CUSTOM_BRDF_DIFFUSE == 4.f ? 0.f : 1.f).xxx;  // not captured yet: vanilla
  int2 p1 = min(int2(saturate(uv) * float2(size1)), int2(size1) - 1);
  int2 p2 = min(int2(saturate(uv) * float2(size2)), int2(size2) - 1);
  float3 albedo = g_ModGBuffer2T.Load(int3(p2, 0)).xyz;
  return DiffuseBrdfScale(n, pos, l, g_ModGBuffer1T.Load(int3(p1, 0)).y, albedo * albedo);
}

// Specular intensity scale for local point, spot and area lights (o1): always keeps characters
// and monsters (material category 1) and metallic surfaces (G-buffer 1 .z, scaled by 1 - metallic)
// protected; without captured G-buffer 1 (t20) returns 1 across all scopes so metallic surfaces
// never lose specular. On non-metallic world surfaces applies CUSTOM_POINT_LIGHT_SPECULAR by scope:
//   0 = Floors (upward-facing world surfaces, world normal .y, including horizontal furniture tops)
//   1 = Smooth World (surfaces within SSR's Max Roughness, including wetness)
//   2 = World (Non-Metallic) (all non-metallic world surfaces)
float PointLightSpecularScale(float4 gbuffer0, float2 uv) {
  if (CUSTOM_POINT_LIGHT_SPECULAR >= 1.f) return 1.f;
  const uint category = ((uint)(gbuffer0.w * 255.f + 0.5f)) >> 5;
  if (category == 1u) return 1.f;

  uint2 size;
  g_ModGBuffer1T.GetDimensions(size.x, size.y);
  if (size.x == 0u) return 1.f;  // no captured G-buffer 1: keep vanilla rather than guessing metallic/roughness
  const int2 p = min(int2(saturate(uv) * float2(size)), int2(size) - 1);
  const float4 material = g_ModGBuffer1T.Load(int3(p, 0));
  const float metallic = saturate(material.z);
  const float roughness = lerp(material.y, 0.2f, saturate((material.w - 0.2f) * 1.25f));

  float mask = 1.f - metallic;
  if (CUSTOM_POINT_LIGHT_SPECULAR_SCOPE < 0.5f) {
    const float3 world_normal = gbuffer0.xyz - 0.5f;
    const float len_sq = dot(world_normal, world_normal);
    const float up = len_sq > 1e-6f ? world_normal.y * rsqrt(len_sq) : 0.f;
    mask *= smoothstep(0.55f, 0.85f, up);
  } else if (CUSTOM_POINT_LIGHT_SPECULAR_SCOPE < 1.5f) {
    if (CUSTOM_SSR_MAX_ROUGHNESS <= 0.f) return 1.f;
    mask *= 1.f - smoothstep(CUSTOM_SSR_MAX_ROUGHNESS * 0.75f, CUSTOM_SSR_MAX_ROUGHNESS, roughness);
  }
  return lerp(1.f, CUSTOM_POINT_LIGHT_SPECULAR, saturate(mask));
}

#endif  // SRC_GAMES_FFXIV_POINT_LIGHT_COMMON_HLSLI_
