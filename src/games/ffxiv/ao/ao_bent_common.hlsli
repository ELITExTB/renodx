#ifndef SRC_GAMES_FFXIV_AO_BENT_COMMON_HLSLI_
#define SRC_GAMES_FFXIV_AO_BENT_COMMON_HLSLI_

// Shared bent-normal, specular occlusion and multi-bounce AO helpers for both the deferred world
// composite (Composite_0x3ED01E99, t23) and the external character/object material shaders
// (renodx/ffxiv-materials.pak, t24).
#include "../shared.h"

// Cosine-weighted spherical cap overlap area (divided by pi) of two cones with half-angles r1, r2
// separated by angle d, C1-smooth between the containment (d = |r1 - r2|) and disjoint (d = r1 + r2)
// boundaries.
float CosineCapOverlap(float r1, float r2, float d) {
  if (d >= r1 + r2) return 0.f;
  const float min_r = min(r1, r2);
  const float s = sin(min_r);
  const float area = s * s;
  if (d <= abs(r1 - r2)) return area;
  const float t = saturate((r1 + r2 - d) / max(2.f * min_r, 1e-4f));
  return area * t * t * (3.f - 2.f * t);
}

// Loads the full-res view-space bent normal and linear cone openness from the bound bent texture,
// clamped to the geometric normal's hemisphere. Returns false when unbound or invalid.
bool LoadBentNormal(Texture2D<float4> bent_tex, float2 sv_pos, float3 geom_normal,
                    out float3 bent_normal, out float bent_openness) {
  bent_normal = geom_normal;
  bent_openness = 1.f;
  if (CUSTOM_AO_BENT_NORMALS <= 0.f && CUSTOM_AO_SPECULAR_OCCLUSION <= 0.f) return false;
  uint2 bent_size;
  bent_tex.GetDimensions(bent_size.x, bent_size.y);
  if (bent_size.x == 0u) return false;
  const float4 bent_sample = bent_tex.Load(int3(min(int2(sv_pos), int2(bent_size) - 1), 0));
  const float3 raw_bent = bent_sample.xyz * 2.f - 1.f;
  const float raw_len_sq = dot(raw_bent, raw_bent);
  if (raw_len_sq <= 1e-4f) return false;
  bent_normal = raw_bent * rsqrt(raw_len_sq);
  const float b_dot_n = dot(bent_normal, geom_normal);
  if (b_dot_n < 0.f) {
    bent_normal = normalize(bent_normal - b_dot_n * geom_normal + 1e-3f * geom_normal);
  }
  bent_openness = saturate(bent_sample.w);
  return true;
}

// Diffuse L1 SH lookup normal: blends geometric normal toward bent normal by CUSTOM_AO_BENT_NORMALS.
float4 MixBentShNormal(float3 geom_normal, float3 bent_normal, bool has_bent) {
  float3 sh_normal = geom_normal;
  if (has_bent && CUSTOM_AO_BENT_NORMALS > 0.f) {
    const float3 mixed = lerp(geom_normal, bent_normal, saturate(CUSTOM_AO_BENT_NORMALS));
    const float mixed_len_sq = dot(mixed, mixed);
    if (mixed_len_sq > 1e-6f) sh_normal = mixed * rsqrt(mixed_len_sq);
  }
  return float4(sh_normal, 1.f);
}

// Bends rough cubemap IBL reflection direction toward the bent normal (scaled by roughness^2),
// keeping mirror-smooth reflections (roughness == 0) and the inactive path bit-exact to raw_refl.
float3 BendRoughReflection(float3 raw_refl, float3 refl_dir, float3 bent_normal, float roughness, bool has_bent) {
  const float bend_weight = roughness * roughness * saturate(CUSTOM_AO_BENT_NORMALS);
  if (!has_bent || bend_weight <= 0.f) return raw_refl;
  const float3 bent_r = lerp(refl_dir, bent_normal, bend_weight);
  const float bent_r_len_sq = dot(bent_r, bent_r);
  return (bent_r_len_sq > 1e-6f ? bent_r * rsqrt(bent_r_len_sq) : raw_refl);
}

// Cone-cone specular occlusion on cubemap IBL: smoothly clamps the open cone axis inside the
// geometric hemisphere (angle(so_axis, N) <= pi/2 - theta_b) so ao -> 1 reaches 1.0 continuously,
// and blends closed cones (bent_openness -> 0) back to scalar ao so the 0.03 AO floor cannot boost
// mirror-smooth IBL.
float ComputeBentSpecularOcclusion(float ao_scalar, float3 geom_normal, float3 refl_dir,
                                   float3 bent_normal, float bent_openness, float roughness, bool has_bent) {
  if (!has_bent || CUSTOM_AO_SPECULAR_OCCLUSION <= 0.f) return ao_scalar;
  const float ao = saturate(ao_scalar);
  float bent_so = 1.f;
  if (ao < 1.f) {
    const float theta_b = acos(sqrt(saturate(1.f - ao)));
    const float max_tilt = max(0.f, 1.57079633f - theta_b);
    const float cos_nb = clamp(dot(geom_normal, bent_normal), -1.f, 1.f);
    const float tilt = acos(cos_nb);
    float3 so_axis = bent_normal;
    if (tilt > max_tilt && tilt > 1e-4f) {
      const float3 tangent = bent_normal - cos_nb * geom_normal;
      const float tangent_len_sq = dot(tangent, tangent);
      if (tangent_len_sq > 1e-8f) {
        float sin_m, cos_m;
        sincos(max_tilt, sin_m, cos_m);
        so_axis = cos_m * geom_normal + sin_m * (tangent * rsqrt(tangent_len_sq));
      } else {
        so_axis = geom_normal;
      }
    }
    const float theta_r = lerp(0.05f, 1.57079633f, roughness * roughness);
    const float theta_occ = acos(clamp(dot(refl_dir, so_axis), -1.f, 1.f));
    const float theta_unocc = acos(clamp(dot(refl_dir, geom_normal), -1.f, 1.f));
    const float occ_area = CosineCapOverlap(theta_r, theta_b, theta_occ);
    const float unocc_area = CosineCapOverlap(theta_r, 1.57079633f, theta_unocc);
    bent_so = (unocc_area > 1e-5f ? saturate(occ_area / unocc_area) : ao);
  }
  bent_so = lerp(ao, bent_so, smoothstep(0.f, 0.08f, bent_openness));
  return lerp(ao_scalar, bent_so, saturate(CUSTOM_AO_SPECULAR_OCCLUSION));
}

// Jimenez et al. (2016) multi-bounce diffuse ambient occlusion polynomial from surface albedo.
float3 ComputeJimenezMultiBounceAo(float ao_scalar, float3 albedo) {
  const float ao = saturate(ao_scalar);
  const float3 alb = saturate(albedo);
  const float3 a = 2.0404f * alb - 0.3324f;
  const float3 b = -4.7951f * alb + 0.6417f;
  const float3 c = 2.7552f * alb + 0.6903f;
  return saturate(max(ao, ao * (c + ao * (b + ao * a))));
}

// Character/object material diffuse AO: blends the game's built-in pow(ao, 1 - min(0.7, albedo))
// approximation toward Jimenez et al. (2016) multi-bounce AO by CUSTOM_AO_MULTI_BOUNCE.
float3 ComputeMaterialDiffuseAo(float3 vanilla_ao, float ao_scalar, float3 albedo) {
  if (CUSTOM_AO_MULTI_BOUNCE <= 0.f) return vanilla_ao;
  return lerp(vanilla_ao, ComputeJimenezMultiBounceAo(ao_scalar, albedo), saturate(CUSTOM_AO_MULTI_BOUNCE));
}

#endif  // SRC_GAMES_FFXIV_AO_BENT_COMMON_HLSLI_
