#ifndef SRC_GAMES_FFXIV_DIFFUSE_BRDF_HLSLI_
#define SRC_GAMES_FFXIV_DIFFUSE_BRDF_HLSLI_
// Diffuse BRDF replacement for FFXIV's light pre-pass.
//
// The game writes Lambert "N.L x light" into its diffuse light buffer; the albedo is applied
// later (0x3ED01E99). So every model here returns the factor that replaces N.L:
//   factor = pi * f_diffuse / albedo * N.L        (Lambert: = N.L)
//
// EON: "EON: A practical energy-preserving rough diffuse BRDF", Portsmouth, Kutz, Hill (2024).
// Hammon: GDC 2017 diffuse for GGX + Smith microsurfaces.
// Proxima: Callisto Protocol diffuse (Jimenez, Petersen et al., SIGGRAPH 2023 Advances), after
//   the MIT licensed Godot port by ElSuicio. Diffuse Fresnel / retroreflection left neutral.
#include "../shared.h"

static const float BRDF_PI = 3.14159265f;

// ---- EON ----------------------------------------------------------------------------------------
static const float EON_C1 = 0.5f - 2.f / (3.f * BRDF_PI);
static const float EON_C2 = 2.f / 3.f - 28.f / (15.f * BRDF_PI);

float EonAlbedoApprox(float mu, float r) {
  float mucomp = 1.f - mu;
  float g_over_pi = mucomp * (0.0571085289f + mucomp * (0.491881867f + mucomp * (-0.332181442f + mucomp * 0.0714429953f)));
  return (1.f + r * g_over_pi) / (1.f + EON_C1 * r);
}

// pi * f_EON / rho * N.L
float3 EonFactor(float3 albedo, float r, float n_dot_l, float n_dot_v, float l_dot_v) {
  float mu_i = max(n_dot_l, 1e-4f);
  float mu_o = max(n_dot_v, 1e-4f);
  float s = l_dot_v - mu_i * mu_o;
  float s_over_t = s > 0.f ? s / max(mu_i, mu_o) : s;
  float af = 1.f / (1.f + EON_C1 * r);
  float single_scatter = af * (1.f + r * s_over_t);  // pi * f_ss / rho

  float ef_o = EonAlbedoApprox(mu_o, r);
  float ef_i = EonAlbedoApprox(mu_i, r);
  float avg_ef = af * (1.f + EON_C2 * r);
  float3 rho = clamp(albedo, 0.f, 0.98f);
  // pi * f_ms / rho, rho_ms / rho = rho * avg / (1 - rho (1 - avg))
  float3 ms_over_rho = rho * avg_ef / (1.f - rho * (1.f - avg_ef));
  const float eps = 1e-7f;
  float3 multi_scatter = ms_over_rho * max(eps, 1.f - ef_o) * max(eps, 1.f - ef_i) / max(eps, 1.f - avg_ef);
  return max(0.f, single_scatter + multi_scatter) * n_dot_l;
}

// ---- Hammon ------------------------------------------------------------------------------------
// Earl Hammon Jr., "PBR Diffuse Lighting for GGX+Smith Microsurfaces", GDC 2017. Matches the game's
// GGX + Smith specular. alpha = GGX alpha (roughness squared, as the game's specular uses it).
// pi * f / rho * N.L, f = rho * single + rho^2 * multi.
float3 HammonFactor(float3 albedo, float alpha, float n_dot_l, float n_dot_v, float n_dot_h, float l_dot_v) {
  float facing = 0.5f + 0.5f * l_dot_v;  // = (V.H)^2, in [0, 1]
  // 1 + 0.5 / N.H: the paper's (0.5 + N.H) / N.H, up to 6x near N.H = 0. With the game's detailed
  // normal maps N.H jumps from pixel to pixel at low sun angles, that turned ground and plants into
  // bright and dark streaks. The floor at 0.5 caps it at 2x.
  float rough = facing * (0.9f - 0.4f * facing) * (1.f + 0.5f / max(n_dot_h, 0.5f));
  float l5 = pow(1.f - n_dot_l, 5.f);
  float v5 = pow(1.f - n_dot_v, 5.f);
  float smooth_term = 1.05f * (1.f - l5) * (1.f - v5);
  float single = lerp(smooth_term, rough, alpha);           // * 1/pi in f, cancelled by pi
  float3 multi = saturate(albedo) * (0.1159f * BRDF_PI) * alpha;
  return max(0.f, single + multi) * n_dot_l;
}

// ---- Proxima ------------------------------------------------------------------------------------
float3 ProximaFactor(float roughness, float n_dot_l, float h_dot_n, float h_dot_l, float l_dot_minus_v, float terminator) {
  float alpha = roughness * roughness;
  float n_dot_l_safe = max(n_dot_l, 1e-4f);
  float theta_h = acos(saturate(h_dot_n));
  float theta_d = acos(saturate(h_dot_l));
  float alpha_s = saturate((1.f - pow(saturate(1.f - theta_d), 3.f)) * (1.f - pow(saturate(1.f - theta_h), 3.f)));
  const float terminator_length = 0.5f;
  float c2 = lerp(1.f, smoothstep(0.f, max(alpha_s * terminator_length, 1e-4f), n_dot_l), alpha_s * terminator);
  float shape = alpha * (-0.55f + 0.19f / n_dot_l_safe) * (1.f - sqrt(max(l_dot_minus_v, 0.f))) + 1.f;
  return max(0.f, shape) * c2 * n_dot_l;
}

// n, position: game view space (position = view vector origin at the camera), l: towards the light.
// Returns the replacement for saturate(N.L).
float3 DiffuseBrdfFactor(float3 n, float3 position, float3 l, float roughness, float3 albedo, float n_dot_l_vanilla) {
  [branch]
  if (CUSTOM_BRDF_DIFFUSE == 4.f) return 0.f.xxx;  // debug: no diffuse sun light (shows if this shader runs)
  if (CUSTOM_BRDF_DIFFUSE == 0.f || n_dot_l_vanilla <= 0.f) return n_dot_l_vanilla.xxx;

  float3 v = normalize(-position);
  float n_dot_l = n_dot_l_vanilla;
  // Foliage is two sided and its normals often face away from the camera (N.V <= 0). The view
  // dependent models have no answer for that: those pixels fade to the vanilla N.L.
  float n_dot_v_raw = dot(n, v);
  float n_dot_v = saturate(n_dot_v_raw);
  float l_dot_v = dot(l, v);
  roughness = saturate(roughness);

  float3 factor;
  if (CUSTOM_BRDF_DIFFUSE == 1.f) {
    factor = EonFactor(albedo, roughness, n_dot_l, n_dot_v, l_dot_v);
  } else {
    float3 h = (v + l) * rsqrt(max(dot(v + l, v + l), 1e-8f));  // l = -v would be 0/0
    factor = (CUSTOM_BRDF_DIFFUSE == 3.f)
                 ? HammonFactor(albedo, roughness * roughness, n_dot_l, n_dot_v, saturate(dot(n, h)), l_dot_v)
                 : ProximaFactor(roughness, n_dot_l, dot(h, n), dot(h, l), max(dot(-v, l), 0.f), CUSTOM_BRDF_TERMINATOR);
  }
  return lerp(n_dot_l_vanilla.xxx, factor, saturate(n_dot_v_raw * 10.f));
}

#endif  // SRC_GAMES_FFXIV_DIFFUSE_BRDF_HLSLI_
