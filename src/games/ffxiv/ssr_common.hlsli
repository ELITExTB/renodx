#ifndef SRC_GAMES_FFXIV_SSR_COMMON_HLSLI_
#define SRC_GAMES_FFXIV_SSR_COMMON_HLSLI_

// Screen space reflections (ssr.hpp): the passes run right before the game's background composite
// with its constant buffers at b0/b1 (camera helpers of the GI, gi_common.hlsli).
#include "./gi_common.hlsli"

static const uint SSR_MIPS = 6u;  // ao_full::kPyramidMips

// View depth (clip w) of a view space position.
float SsrDepth(float3 view_position) {
  return dot(gi_camera[GI_PROJECTION + 3u], float4(view_position, 1.f));
}

// Hi-Z pyramid (ssr_hiz_build / ssr_hiz_downsample): level L (1..SSR_HIZ_LEVELS, mip L - 1 of the
// texture) holds per cell of 2^L x 2^L pixels x = the closest surface's 1 / depth (max), y = the
// farthest surface's 1 / depth (min); sky counts in neither (EMPTY). Level 0 is the view position
// texture itself. Odd sizes: the last column / row of a level also takes the source's third
// texel, so every pixel is covered by the cell min(pixel >> L, size_L - 1) (conservative).
static const uint SSR_HIZ_LEVELS = 6u;  // ao_full::kPyramidMips
static const float2 SSR_HIZ_EMPTY = float2(0.f, 3.0e38f);

float2 SsrHizMerge(float2 a, float2 b) {
  return float2(max(a.x, b.x), min(a.y, b.y));
}

float2 SsrHizTexel(float3 view_position) {
  if (!GiIsSurface(view_position)) return SSR_HIZ_EMPTY;
  const float k = 1.f / max(SsrDepth(view_position), 1e-4f);
  return float2(k, k);
}

// Last source texel (inclusive) a destination texel takes: 2 t + 1, at the last texel the rest of
// the source (2 t + 2 at odd sizes).
uint2 SsrHizLast(uint2 texel, uint2 size, uint2 source_size) {
  const uint2 last = texel * 2u + 1u;
  return min(uint2(texel.x + 1u == size.x ? source_size.x - 1u : last.x,
                   texel.y + 1u == size.y ? source_size.y - 1u : last.y),
             source_size - 1u);
}

// The composite's roughness (0 = mirror): G-buffer 1 .y, pulled towards 0.2 by wetness (.w).
float SsrRoughness(float4 gbuffer1) {
  return lerp(gbuffer1.y, 0.2f, saturate((gbuffer1.w - 0.2f) * 1.25f));
}

// Smoother than this a surface traces its mirror ray (alpha 0.0025: the lobe is below a pixel).
static const float SSR_MIRROR_ROUGHNESS = 0.05f;

struct SsrSurface {
  float3 position;   // view space
  float3 normal;     // the reflection normal (view space)
  float3 geometric;  // G-buffer 0's normal (view space)
  float roughness;
};

// The reflecting surface at a full res pixel; false for sky, rougher than Max Roughness or facing
// away. The game's own SSR (0x9BDF8B36) reflects with G-buffer 4's normal where G-buffer 4 holds
// no emissive (.w <= 0) and G-buffer 1 no specular color (.x < 1): there it is a second, smoother
// normal (the composite lights with G-buffer 0's, wood grain and all).
bool SsrLoadSurface(Texture2D<float4> view_position, Texture2D<float4> gbuffer, Texture2D<float4> gbuffer1,
                    Texture2D<float4> gbuffer4, int2 pixel, out SsrSurface surface) {
  surface = (SsrSurface)0;
  surface.position = view_position.Load(int3(pixel, 0)).xyz;
  if (!GiIsSurface(surface.position)) return false;
  const float4 material = gbuffer1.Load(int3(pixel, 0));
  surface.roughness = SsrRoughness(material);
  if (surface.roughness >= CUSTOM_SSR_MAX_ROUGHNESS) return false;
  const float4 gbuffer4_value = gbuffer4.Load(int3(pixel, 0));
  const bool reflection_normal = gbuffer4_value.w <= 0.f && material.x < 1.f
                                 && dot(gbuffer4_value.xyz, gbuffer4_value.xyz) > 0.01f  // not cleared
                                 && any(abs(gbuffer4_value.xyz - 0.5f) > 0.01f);         // not a zero normal
  surface.geometric = GiViewNormal(gbuffer.Load(int3(pixel, 0)));
  surface.normal = reflection_normal ? GiViewNormal(gbuffer4_value) : surface.geometric;
  return dot(surface.normal, -surface.position) > 0.f;
}

// Unit vector <-> octahedral (-1..1, stored as float16).
float2 SsrOctEncode(float3 n) {
  n /= abs(n.x) + abs(n.y) + abs(n.z);
  return n.z >= 0.f ? n.xy : (1.f - abs(n.yx)) * float2(n.x >= 0.f ? 1.f : -1.f, n.y >= 0.f ? 1.f : -1.f);
}

float3 SsrOctDecode(float2 e) {
  float3 n = float3(e, 1.f - abs(e.x) - abs(e.y));
  const float t = saturate(-n.z);
  n.x += (n.x >= 0.f) ? -t : t;
  n.y += (n.y >= 0.f) ? -t : t;
  return normalize(n);
}

// Half res trace: each texel traces one of its 2x2 full res pixels, a different one each frame,
// so over 4 frames every pixel is traced itself (mirrors converge to full res sharpness).
static const uint2 SSR_HALF_OFFSETS[4] = {uint2(0u, 0u), uint2(1u, 1u), uint2(1u, 0u), uint2(0u, 1u)};

uint2 SsrTracedPixel(uint2 half_pixel, uint2 size) {
  return min(half_pixel * 2u + SSR_HALF_OFFSETS[uint(CUSTOM_FRAME_INDEX) & 3u], size - 1u);
}

// GGX normal distribution (alpha = roughness^2).
float SsrDggx(float n_dot_h, float alpha) {
  const float a2 = alpha * alpha;
  const float d = n_dot_h * n_dot_h * (a2 - 1.f) + 1.f;
  return a2 / (GI_PI * d * d);
}

// pdf of a reflected direction sampled from GGX's visible normals: D G1 / (4 N.V).
float SsrVndfPdf(float n_dot_v, float n_dot_h, float alpha) {
  n_dot_v = max(n_dot_v, 1e-4f);
  const float a2 = alpha * alpha;
  const float g1 = 2.f * n_dot_v / (n_dot_v + sqrt(a2 + (1.f - a2) * n_dot_v * n_dot_v));
  return clamp(SsrDggx(max(n_dot_h, 1e-5f), alpha) * g1 / (4.f * n_dot_v), 1e-4f, 60000.f);
}

// Reflected direction by GGX visible normals (Heitz 2018, "Sampling the GGX Distribution of
// Visible Normals"; own implementation) and its pdf (D G1 / (4 N.V)).
float3 SsrSampleVndf(float3 view, float3 normal, float alpha, float u1, float u2, out float pdf) {
  // Orthonormal basis around the normal (Duff et al. 2017).
  const float sign_z = normal.z >= 0.f ? 1.f : -1.f;
  const float a = -1.f / (sign_z + normal.z);
  const float b = normal.x * normal.y * a;
  const float3 tangent = float3(1.f + sign_z * normal.x * normal.x * a, sign_z * b, -sign_z * normal.x);
  const float3 bitangent = float3(b, sign_z + normal.y * normal.y * a, -normal.y);

  const float3 v_local = float3(dot(view, tangent), dot(view, bitangent), dot(view, normal));
  const float3 v_h = normalize(float3(alpha * v_local.x, alpha * v_local.y, v_local.z));
  const float len_sq = v_h.x * v_h.x + v_h.y * v_h.y;
  const float3 t1_axis = len_sq > 1e-7f ? float3(-v_h.y, v_h.x, 0.f) * rsqrt(len_sq) : float3(1.f, 0.f, 0.f);
  const float3 t2_axis = cross(v_h, t1_axis);
  const float r = sqrt(u2);
  const float phi = 2.f * GI_PI * u1;
  const float t1 = r * cos(phi);
  const float blend = 0.5f * (1.f + v_h.z);
  const float t2 = (1.f - blend) * sqrt(max(1.f - t1 * t1, 0.f)) + blend * r * sin(phi);
  const float3 n_h = t1 * t1_axis + t2 * t2_axis + sqrt(max(0.f, 1.f - t1 * t1 - t2 * t2)) * v_h;
  const float3 h_local = normalize(float3(alpha * n_h.x, alpha * n_h.y, max(n_h.z, 0.f)));
  const float3 h = normalize(tangent * h_local.x + bitangent * h_local.y + normal * h_local.z);

  pdf = SsrVndfPdf(dot(normal, view), dot(normal, h), alpha);
  return reflect(-view, h);
}

// Compressed colors (c / (1 + max channel)) for averaging: single bright samples weigh little, an
// evenly bright area keeps its value after SsrExpand. The brightest channel, not the luma: with
// luma a saturated neon (blue 64: luma 4.6) stayed at 11 in its blue channel and went through the
// resolve, the temporal clamp and the blur almost undamped (Melchior, Dec 13).
float SsrPeak(float3 color) {
  return max(color.r, max(color.g, color.b));
}
float3 SsrCompress(float3 color) {
  return color / (1.f + SsrPeak(color));
}
float3 SsrExpand(float3 compressed) {
  return max(compressed / max(1.f - SsrPeak(compressed), 1e-2f), 0.f);
}

// Reprojection check: how far last frame's view position at the reprojected pixel lies from where
// this frame's surface was last frame (both in last frame's view space), relative to a tolerance
// (> 1: another surface was there, e.g. the wall behind a thin branch, or the sky).
float SsrReprojectionError(float3 previous_position, float3 expected) {
  if (!GiIsSurface(previous_position)) return 2.f;
  const float expected_distance = length(expected);
  return abs(length(previous_position) - expected_distance) / (0.05f + 0.02f * expected_distance);
}

#endif  // SRC_GAMES_FFXIV_SSR_COMMON_HLSLI_
