#ifndef SRC_GAMES_FFXIV_SCREEN_SPACE_SHADOWS_HLSLI_
#define SRC_GAMES_FFXIV_SCREEN_SPACE_SHADOWS_HLSLI_
// Screen space contact shadows (own implementation: a short ray march through the depth buffer
// towards the light; not based on Bend Studio's code).
// Included by the sun and light pre-pass shaders after their resource declarations; uses their
// g_CommonParameter, g_CameraParameter and g_SamplerDepth (full res hardware depth).

float SssViewDepth(float2 ndc, float device_depth) {
  float4 p = float4(ndc, max(9.99999997e-007, device_depth), 1.f);
  float z = dot(g_CameraParameter.m_InverseProjectionMatrix._m20_m21_m22_m23, p);
  float w = dot(g_CameraParameter.m_InverseProjectionMatrix._m30_m31_m32_m33, p);
  return abs(z / w);
}

// pixel: SV_Position.xy, position/normal: view space, light: normalized view space direction
// towards the light, max_length: distance to the light (point lights). Returns the visibility (1 = lit).
float ScreenSpaceShadowRay(float2 pixel, float3 position, float3 normal, float3 light, float max_length, int steps) {
  if (dot(normal, light) <= 0.f) return 1.f;  // self shadowed anyway

  float view_depth = abs(position.z);
  // Length in world units, a bit longer further away so distant detail keeps its shadows.
  float ray_length = min(CUSTOM_SSS_LENGTH * (1.f + view_depth * 0.02f), max_length);
  if (ray_length <= 0.f) return 1.f;
  float thickness = CUSTOM_SSS_THICKNESS * (1.f + view_depth * 0.02f);
  float step_length = ray_length / steps;

  // Interleaved gradient noise jitter (smoothed by the game's TAA).
  float jitter = frac(52.9829189f * frac(dot(pixel, float2(0.06711056f, 0.00583715f))));
  float3 origin = position + normal * (0.01f + view_depth * 0.0005f);

  float occlusion = 0.f;
  [loop]
  for (int i = 0; i < steps; ++i) {
    float3 sample_position = origin + light * (step_length * (float(i) + jitter));
    float4 clip = float4(dot(g_CameraParameter.m_ProjectionMatrix._m00_m01_m02_m03, float4(sample_position, 1.f)),
                         dot(g_CameraParameter.m_ProjectionMatrix._m10_m11_m12_m13, float4(sample_position, 1.f)),
                         0.f,
                         dot(g_CameraParameter.m_ProjectionMatrix._m30_m31_m32_m33, float4(sample_position, 1.f)));
    if (clip.w <= 0.f) break;
    float2 ndc = clip.xy / clip.w;
    // NDC -> pixel (inverse of m_Viewport) -> texture uv (m_RenderTarget)
    float2 sample_pixel = (ndc - g_CommonParameter.m_Viewport.zw) / g_CommonParameter.m_Viewport.xy;
    float2 uv = sample_pixel * g_CommonParameter.m_RenderTarget.xy + g_CommonParameter.m_RenderTarget.zw;
    if (any(uv < 0.f) || any(uv > 1.f)) break;

    float scene_depth = SssViewDepth(ndc, g_SamplerDepth_T.SampleLevel(g_SamplerDepth_S_s, uv, 0).x);
    float ray_depth = abs(sample_position.z);
    float delta = ray_depth - scene_depth;  // > 0: geometry in front of the ray
    if (delta > 0.f && delta < thickness) {
      // Fade out towards the ray end and the screen border.
      float2 border = saturate(min(uv, 1.f - uv) * 20.f);
      occlusion = (1.f - float(i) / steps) * border.x * border.y;
      break;
    }
  }
  return 1.f - saturate(occlusion) * CUSTOM_SSS_STRENGTH;
}

// Sun: light is the view space direction towards the sun.
float ScreenSpaceShadow(float2 pixel, float3 position, float3 normal, float3 light) {
  [branch]
  if (CUSTOM_SSS == 0.f || CUSTOM_SSS_STRENGTH <= 0.f) return 1.f;
  return ScreenSpaceShadowRay(pixel, position, normal, light, 1e30f, 24);
}

// Light pre-pass lights: light_vector is unnormalized (light position - position) for point/spot
// lights; directional = true for area/plane lights that only give a direction.
float ScreenSpaceShadowLight(float2 pixel, float3 position, float3 normal, float3 light_vector, bool directional) {
  [branch]
  if (CUSTOM_SSS == 0.f || CUSTOM_SSS_POINT_LIGHTS == 0.f || CUSTOM_SSS_STRENGTH <= 0.f) return 1.f;
  float distance_to_light = directional ? 1e30f : length(light_vector);
  float3 light = light_vector * rsqrt(max(dot(light_vector, light_vector), 1e-12f));
  // Stop a bit short of the light so the lamp's own mesh doesn't shadow it.
  return ScreenSpaceShadowRay(pixel, position, normal, light, distance_to_light * 0.8f, 16);
}

#endif  // SRC_GAMES_FFXIV_SCREEN_SPACE_SHADOWS_HLSLI_
