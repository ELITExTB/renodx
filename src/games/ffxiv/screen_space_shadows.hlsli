#ifndef SRC_GAMES_FFXIV_SCREEN_SPACE_SHADOWS_HLSLI_
#define SRC_GAMES_FFXIV_SCREEN_SPACE_SHADOWS_HLSLI_
// Screen space contact shadows (own implementation: a short ray march through the depth buffer
// towards the light; not based on Bend Studio's code).
// Included by the sun and light pre-pass shaders after their resource declarations; uses their
// g_CommonParameter, g_CameraParameter and g_SamplerDepth (full res hardware depth).

// View depth from the hardware depth. The z and w rows of an (also off-center or jittered)
// perspective inverse projection don't depend on x/y, so only 4 matrix entries are needed.
float SssViewDepth(float device_depth) {
  float d = max(9.99999997e-007, device_depth);
  float z = g_CameraParameter.m_InverseProjectionMatrix._m22 * d + g_CameraParameter.m_InverseProjectionMatrix._m23;
  float w = g_CameraParameter.m_InverseProjectionMatrix._m32 * d + g_CameraParameter.m_InverseProjectionMatrix._m33;
  return abs(z / w);
}

// Clip space x, y, w (returned as .xyz) of a view space position (or direction with w = 0).
float3 SssClipXYW(float4 p) {
  return float3(dot(g_CameraParameter.m_ProjectionMatrix._m00_m01_m02_m03, p),
                dot(g_CameraParameter.m_ProjectionMatrix._m10_m11_m12_m13, p),
                dot(g_CameraParameter.m_ProjectionMatrix._m30_m31_m32_m33, p));
}

// pixel: SV_Position.xy, position/normal: view space, light: normalized view space direction
// towards the light, max_length: distance to the light (point lights), max_steps: upper step count.
// Returns the visibility (1 = lit).
float ScreenSpaceShadowRay(float2 pixel, float3 position, float3 normal, float3 light, float max_length, int max_steps) {
  if (dot(normal, light) <= 0.f) return 1.f;  // self shadowed anyway

  float view_depth = abs(position.z);
  // Length in world units, a bit longer further away so distant detail keeps its shadows.
  float ray_length = min(CUSTOM_SSS_LENGTH * (1.f + view_depth * 0.02f), max_length);
  if (ray_length <= 0.f) return 1.f;
  float thickness = CUSTOM_SSS_THICKNESS * (1.f + view_depth * 0.02f);
  float3 origin = position + normal * (0.01f + view_depth * 0.0005f);

  // The projection is linear, so the ray is marched directly in clip space: start + t * delta.
  float3 clip_start = SssClipXYW(float4(origin, 1.f));
  float3 clip_delta = SssClipXYW(float4(light * ray_length, 0.f));
  // Signed view z is linear along the ray too; abs() per sample stays exact if the ray crosses z = 0.
  float z_start = origin.z;
  float z_delta = light.z * ray_length;

  // Steps by the ray's length on screen (~1 step per 2 pixels): distant pixels need few.
  int steps = max_steps;
  float3 clip_end = clip_start + clip_delta;
  if (clip_start.z > 0.f && clip_end.z > 0.f) {  // .z holds w
    float2 screen = (clip_end.xy / clip_end.z - clip_start.xy / clip_start.z) / g_CommonParameter.m_Viewport.xy;
    steps = clamp(int(ceil(length(screen) * 0.5f)), 4, max_steps);
  }

  // Interleaved gradient noise jitter, moved every frame so the game's TAA can average it.
  float2 noise_pixel = pixel + 5.588238f * CUSTOM_FRAME_INDEX;
  float jitter = frac(52.9829189f * frac(dot(noise_pixel, float2(0.06711056f, 0.00583715f))));

  float occlusion = 0.f;
  [loop]
  for (int i = 0; i < steps; ++i) {
    float t = (float(i) + jitter) / steps;
    float3 clip = clip_start + clip_delta * t;
    if (clip.z <= 0.f) break;
    float2 ndc = clip.xy / clip.z;
    // NDC -> pixel (inverse of m_Viewport) -> texture uv (m_RenderTarget)
    float2 sample_pixel = (ndc - g_CommonParameter.m_Viewport.zw) / g_CommonParameter.m_Viewport.xy;
    float2 uv = sample_pixel * g_CommonParameter.m_RenderTarget.xy + g_CommonParameter.m_RenderTarget.zw;
    if (any(uv < 0.f) || any(uv > 1.f)) break;

    float scene_depth = SssViewDepth(g_SamplerDepth_T.SampleLevel(g_SamplerDepth_S_s, uv, 0).x);
    float delta = abs(z_start + z_delta * t) - scene_depth;  // > 0: geometry in front of the ray
    if (delta > 0.f && delta < thickness) {
      // Fade out towards the ray end and the screen border.
      float2 border = saturate(min(uv, 1.f - uv) * 20.f);
      occlusion = (1.f - t) * border.x * border.y;
      break;
    }
  }
  return 1.f - saturate(occlusion) * CUSTOM_SSS_STRENGTH;
}

// Sun: light is the view space direction towards the sun. The sun shaders apply this to the shadow
// visibility before the game squares it, so it acts like the game's own sun shadows (contact^2, e.g.
// strength 50 darkens by 75%). Point lights use it linearly. Kept on purpose: the default strength
// was tuned with this response.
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
