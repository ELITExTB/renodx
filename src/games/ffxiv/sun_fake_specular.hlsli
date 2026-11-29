// Fake specular lights of the sun pass (rim / catch lights the game adds on characters).
// The game ships the sun shader with 1, 2 or 3 of them; the including shader sets
// SUN_FAKE_SPECULAR_COUNT (2 or 3) before using SunFakeSpecular.
#ifndef SUN_FAKE_SPECULAR_HLSLI
#define SUN_FAKE_SPECULAR_HLSLI

// Specular of one fake specular light, as in the game's shader (hair: Kajiya style lobe, else GGX).
// n, v: view space normal and direction to the camera, f0: specular color, roughness: G-buffer roughness.
float3 FakeSpecularLight(float3 l, float3 n, float3 v, float hair_power, bool is_hair, float3 f0, float roughness) {
  float n_dot_l = saturate(dot(n, l));
  if (!(n_dot_l > 0)) return 0;
  float3 spec;
  if (is_hair) {
    float3 reflected = n * (-2.f * dot(-v, n)) - v;
    float lobe = exp2(log2(saturate(dot(reflected, l))) * hair_power);
    float fade = 1.f - n_dot_l;
    fade = min(1.f, fade * fade * -3.f + 3.f);
    spec = fade * lobe;
  } else {
    float n_dot_v = dot(n, v);
    float3 h = normalize(v + l);
    float f = 1.f - saturate(dot(v, h));
    f = f * f * f * f * f;
    float3 fresnel = (1.f - f0) * f + f0;
    float x = n_dot_l * abs(n_dot_v);
    float n_dot_h = saturate(dot(n, h));
    float a = max(0.001f, roughness * roughness);
    float a2 = a * a;
    float d = n_dot_h * n_dot_h * (a * a - 1.f) + 1.f;
    float distribution = a2 * rcp(3.14159274f * d * d);
    float k = (roughness + 1.f) * (roughness + 1.f) * 0.125f;
    float geometry = (n_dot_l * rcp(n_dot_l * (1.f - k) + k)) * (abs(n_dot_v) * rcp(abs(n_dot_v) * (1.f - k) + k));
    spec = fresnel * distribution * geometry * rcp(4.f * x);
    spec = (x <= 0.f) ? 0.f : spec;
  }
  float weight = is_hair ? 1.f : n_dot_l * 3.14159274f;
  return min(100.f, spec * weight);
}

// Sum of the fake specular lights. Only the first one is gated by the G-buffer flag, the others
// are not (as in the disassembly of 0x9DC59665 / 0x6A2EEAD2).
float3 SunFakeSpecular(float3 n, float3 v, float hair_power, bool is_hair, float3 f0, float roughness, bool first_enabled) {
  float3 sum = first_enabled
                   ? FakeSpecularLight(g_FakeSpecularParam[0].m_Direction.xyz, n, v, hair_power, is_hair, f0, roughness) * g_FakeSpecularParam[0].m_Color.xyz
                   : 0;
  sum += FakeSpecularLight(g_FakeSpecularParam[1].m_Direction.xyz, n, v, hair_power, is_hair, f0, roughness) * g_FakeSpecularParam[1].m_Color.xyz;
#if SUN_FAKE_SPECULAR_COUNT >= 3
  sum += FakeSpecularLight(g_FakeSpecularParam[2].m_Direction.xyz, n, v, hair_power, is_hair, f0, roughness) * g_FakeSpecularParam[2].m_Color.xyz;
#endif
  return sum;
}

#endif  // SUN_FAKE_SPECULAR_HLSLI
