// Ambient occlusion main pass (the game's is Intel's XeGTAO at half resolution: 6 slices x 3 steps,
// horizon based). Replaced by GT-VBAO when enabled: the same slices and depth samples, but each
// sample is a surface of finite thickness that covers only the sectors between its front and its
// back (visibility bitmask, Therrien, Levesque and Gilet 2023), so light passes behind thin
// objects instead of the dark halos a height field gives them. Sectors are weighted with GTAO's
// cosine integral (as Mirko Salm's GT-VBAO), so open surfaces keep the vanilla brightness.
// Inputs, outputs and the edges for the game's denoiser are unchanged.
#include "../shared.h"

cbuffer g_CameraParameter : register(b0) {
  row_major float3x4 m_ViewMatrix : packoffset(c0);
}

// XeGTAO constants as the game packs them:
//   [0] x effect radius, y radius multiplier (far), z falloff range, w denoise beta
//   [1] x/y depth unpack, z sample distribution power, w thin occluder compensation
//   [2] xy viewport size, zw pixel size
//   [3] uv -> view ray (mul xy, add zw)
//   [4] x noise index, y final value power, z view space pixel size per unit depth
//   [5] x/y extra thin occluder compensation of material ids 1 / 7
cbuffer cConstant0 : register(b1) {
  float4 cConstant0[6] : packoffset(c0);
}

SamplerState g_PrefilterDepthS_s : register(s0);
SamplerState g_srcNormalmapS_s : register(s1);
Texture2D<float4> g_PrefilterDepthT : register(t0);
Texture2D<float4> g_srcHilbertLUTT : register(t1);
Texture2D<float4> g_srcNormalmapT : register(t2);
RWTexture2D<float> u_ao : register(u5);
RWTexture2D<float> u_edges : register(u6);

static const float PI = 3.14159265f;
static const float PI_HALF = 1.57079633f;
static const uint SECTORS = 32u;

float FastACos(float x) {
  float res = -0.156583f * abs(x) + PI_HALF;
  res *= sqrt(1.f - abs(x));
  return x >= 0.f ? res : PI - res;
}

float3 ViewPosition(float2 uv, float z) {
  return float3((cConstant0[3].xy * uv + cConstant0[3].zw) * z, z);
}

uint MaterialId(int2 pixel) {
  return ((uint)(g_srcNormalmapT.Load(int3(pixel, 0)).w * 255.f + 0.5f)) >> 5;
}

float MaterialThinCompensation(int2 pixel) {
  uint id = MaterialId(pixel);
  return id == 1u ? cConstant0[5].x : (id == 7u ? cConstant0[5].y : 0.f);
}

// GTAO's cosine weighted integral from the view vector to the signed angle h (slice normal at n).
float SliceIntegral(float h, float n, float cos_n, float sin_n) {
  float value = 0.25f * (-cos(2.f * h - n) + cos_n + 2.f * h * sin_n);
  return h >= 0.f ? value : -value;
}

// Sectors covered by an occluder spanning the signed view angles [a, b] (a <= b).
uint SectorMask(float a, float b, float n) {
  float t0 = saturate((a - (n - PI_HALF)) / PI);
  float t1 = saturate((b - (n - PI_HALF)) / PI);
  // An empty interval covers no sector (both ends beyond the same horizon saturate to one value,
  // and the quantization below would still set that edge's sector).
  if (t1 <= t0) return 0u;
  uint start = min((uint)(t0 * SECTORS), SECTORS - 1u);
  uint end = (uint)ceil(t1 * SECTORS);
  uint count = end > start ? end - start : 0u;
  uint bits = count >= SECTORS ? 0xFFFFFFFFu : ((1u << count) - 1u);
  return bits << start;
}

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  const uint2 pixel = vThreadID.xy;
  const float2 pixel_size = cConstant0[2].zw;

  // Depth edges for the game's denoiser (vanilla XeGTAO CalculateEdges / PackEdges).
  float2 corner_uv = float2(pixel) * pixel_size;
  float4 values_ul = g_PrefilterDepthT.GatherRed(g_PrefilterDepthS_s, corner_uv);
  float4 values_br = g_PrefilterDepthT.GatherRed(g_PrefilterDepthS_s, corner_uv, int2(1, 1));
  float center_z = values_ul.y;
  {
    float4 edges = float4(values_ul.x, values_br.z, values_ul.z, values_br.x) - center_z;
    float2 slopes = 0.5f * float2(edges.y - edges.x, edges.w - edges.z);
    float4 adjusted = edges + float4(slopes.x, -slopes.x, slopes.y, -slopes.y);
    edges = min(abs(edges), abs(adjusted));
    edges = saturate(1.25f - edges / (center_z * 0.011f));
    edges = round(edges * 2.9f);
    u_edges[pixel] = dot(edges, float4(64.f / 255.f, 16.f / 255.f, 4.f / 255.f, 1.f / 255.f));
  }

  if (center_z <= 0.f) {
    u_ao[pixel] = 1.f;
    return;
  }

  // Noise (vanilla: Hilbert index + 288 per frame through R2).
  uint frame = ((uint)cConstant0[4].x) & 63u;
  uint hilbert = (uint)(g_srcHilbertLUTT.Load(int3(pixel & 63u, 0)).x * 65536.f);
  uint noise_index = hilbert + 288u * frame;
  float2 noise = frac(float(noise_index) * float2(0.754877687f, 0.569840312f) + 0.5f);
  float noise_slice = noise.x;
  float noise_sample = noise.y;

  // View space normal (vanilla).
  float3 normal_raw = g_srcNormalmapT.SampleLevel(g_srcNormalmapS_s, corner_uv, 0).xyz - 0.5f;
  float3 normal = float3(
      dot(m_ViewMatrix._m00_m01_m02, normal_raw),
      dot(m_ViewMatrix._m10_m11_m12, normal_raw),
      -dot(m_ViewMatrix._m20_m21_m22, normal_raw));
  normal = normalize(normal);

  float2 uv = (float2(pixel) + 0.5f) * pixel_size;
  float pixel_z = center_z * 0.9992f;
  float3 position = ViewPosition(uv, pixel_z);
  float3 view_vec = normalize(-position);
  // Back facing normals bent towards the view; the bias keeps one exactly opposite from becoming zero.
  const float normal_dot_view = dot(normal, view_vec);
  if (normal_dot_view < 0.f) normal = normalize(normal + (1e-3f - normal_dot_view) * view_vec);

  // Radius: the game blends its multiplier from 0.25 (near) to [0].y (far).
  float radius_blend = saturate(0.5f * (center_z * 0.9992f - 0.5f));
  float effect_radius = cConstant0[0].x * lerp(0.25f, cConstant0[0].y, radius_blend) * CUSTOM_AO_RADIUS;
  float falloff_range = cConstant0[0].z * effect_radius;
  float falloff_from = (1.f - cConstant0[0].z) * effect_radius;
  float falloff_mul = -1.f / falloff_range;
  float falloff_add = falloff_from / falloff_range + 1.f;
  float thickness = effect_radius * CUSTOM_AO_THICKNESS;

  bool use_material = MaterialId(int2(pixel)) != 1u && MaterialId(int2(pixel)) != 7u;

  float screen_radius = effect_radius / (cConstant0[4].z * pixel_z);
  float visibility = saturate((10.f - screen_radius) * 0.01f) * 0.5f;
  float min_s = 1.3f / screen_radius;

  // Quality: Low 4x4, Medium 6x6, High 8x8, Ultra 9x12 (slices x steps per side). Vanilla: 6x3.
  const uint quality = (uint)CUSTOM_AO_QUALITY;
  const uint slice_count = quality == 0u ? 4u : (quality == 1u ? 6u : (quality == 2u ? 8u : 9u));
  const uint step_count = quality == 0u ? 4u : (quality == 1u ? 6u : (quality == 2u ? 8u : 12u));
  const float thin_base = 1.f + cConstant0[1].w;

  [loop]
  for (uint slice = 0u; slice < slice_count; ++slice) {
    float phi = (float(slice) + noise_slice) * (PI / float(slice_count));
    float sin_phi, cos_phi;
    sincos(phi, sin_phi, cos_phi);
    float2 omega = float2(cos_phi, -sin_phi) * screen_radius;

    float3 direction = float3(cos_phi, sin_phi, 0.f);
    float3 ortho_direction = direction - dot(direction, view_vec) * view_vec;
    float3 axis = normalize(cross(ortho_direction, view_vec));
    float3 projected_normal = normal - axis * dot(normal, axis);
    float sign_n = sign(dot(ortho_direction, projected_normal));
    float projected_length = length(projected_normal);
    float cos_n = saturate(dot(projected_normal, view_vec) / projected_length);
    float n = sign_n * FastACos(cos_n);
    float sin_n_s = sin(n);
    float cos_n_s = cos(n);

    uint occluded = 0u;

    [loop]
    for (uint step = 0u; step < step_count; ++step) {
      float step_noise = frac(noise_sample + float(slice + step * slice_count) * 0.618034f);
      float s = (float(step) + step_noise) / float(step_count);
      s = pow(s, cConstant0[1].z) + min_s;
      float2 offset_px = s * omega;
      float mip = clamp(log2(length(offset_px)) - 3.3f, 0.f, 5.f);
      float2 offset_uv = round(offset_px) * pixel_size;

      [unroll]
      for (int side = 0; side < 2; ++side) {
        float side_sign = side == 0 ? 1.f : -1.f;
        float2 sample_uv = uv + side_sign * offset_uv;
        float sample_z = g_PrefilterDepthT.SampleLevel(g_PrefilterDepthS_s, sample_uv, mip).x;
        float3 delta = ViewPosition(sample_uv, sample_z) - position;

        float thin = thin_base;
        if (use_material) {
          thin += MaterialThinCompensation(int2(float2(pixel) + side_sign * offset_px + 0.5f));
        }
        float weight = saturate(length(float3(delta.xy, delta.z * thin)) * falloff_mul + falloff_add);
        if (weight <= step_noise) continue;

        float front = FastACos(clamp(dot(normalize(delta), view_vec), -1.f, 1.f));
        float back = FastACos(clamp(dot(normalize(delta - view_vec * thickness), view_vec), -1.f, 1.f));
        // +offset is the positive side of the slice (XeGTAO h1), -offset the negative (h0).
        float a = side == 0 ? front : -back;
        float b = side == 0 ? back : -front;
        occluded |= SectorMask(min(a, b), max(a, b), n);
      }
    }

    // Cosine weighted share of the open sectors.
    float open = 0.f;
    float previous = SliceIntegral(n - PI_HALF, n, cos_n_s, sin_n_s);
    [loop]
    for (uint k = 0u; k < SECTORS; ++k) {
      float current = SliceIntegral(n - PI_HALF + PI * float(k + 1u) / float(SECTORS), n, cos_n_s, sin_n_s);
      if ((occluded & (1u << k)) == 0u) open += current - previous;
      previous = current;
    }

    projected_length = lerp(projected_length, 1.f, 0.05f);
    visibility += projected_length * open;
  }

  visibility /= float(slice_count);
  visibility = pow(max(visibility, 1e-6f), cConstant0[4].y * CUSTOM_AO_STRENGTH);
  visibility = max(0.03f, visibility);
  u_ao[pixel] = min(1.f, visibility / 1.5f);
}
