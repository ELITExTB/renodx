// Full resolution GT-VBAO main pass. Dispatched by the addon right after the game's AO main pass
// (0xB88AE7DF), so its camera constants (b0), XeGTAO constants (b1) and Hilbert LUT (t1) are still
// bound. t20 is the mod's full res depth pyramid (x linear depth, y material thin compensation,
// 6 mips), t21 the game's full res G-buffer normals.
#include "./ao_full_common.hlsli"

cbuffer g_CameraParameter : register(b0) {
  row_major float3x4 m_ViewMatrix : packoffset(c0);
}

// [0] x radius, y far radius multiplier, z falloff range  [1] xy depth unpack, z distribution power,
// w thin occluder compensation  [2] half res size/pixel size  [3] uv -> view ray
// [4] x noise index, y final power, z half res view space pixel size per unit depth  [5] material ids
cbuffer cConstant0 : register(b1) {
  float4 cConstant0[6] : packoffset(c0);
}

Texture2D<float4> g_srcHilbertLUTT : register(t1);
Texture2D<float2> g_PyramidT : register(t20);          // full res linear depth + thin compensation, 6 mips
Texture2D<float4> g_FullNormalT : register(t21);       // full res G-buffer: xyz world normal + 0.5, w material
RWTexture2D<float2> u_ao : register(u0);  // x, y: AO (y: without sky occlusion, the same here)
RWTexture2D<float> u_edges : register(u1);

static uint2 g_size;

float FastACos(float x) {
  float res = -0.156583f * abs(x) + AO_PI_HALF;
  res *= sqrt(1.f - abs(x));
  return x >= 0.f ? res : AO_PI - res;
}

static const uint PYRAMID_MIPS = 6u;

float2 LoadPyramid(int2 pixel, uint mip) {
  int2 mip_size = max(int2(g_size >> mip), int2(1, 1));
  return g_PyramidT.Load(int3(clamp(pixel >> mip, int2(0, 0), mip_size - 1), mip));
}

float LinearDepth(int2 pixel) {
  return LoadPyramid(pixel, 0u).x;
}

float3 ViewPosition(float2 uv, float z) {
  return float3((cConstant0[3].xy * uv + cConstant0[3].zw) * z, z);
}

float SliceIntegral(float h, float n, float cos_n, float sin_n) {
  float value = 0.25f * (-cos(2.f * h - n) + cos_n + 2.f * h * sin_n);
  return h >= 0.f ? value : -value;
}

uint SectorMask(float a, float b, float n) {
  float t0 = saturate((a - (n - AO_PI_HALF)) / AO_PI);
  float t1 = saturate((b - (n - AO_PI_HALF)) / AO_PI);
  // An empty interval covers no sector (both ends beyond the same horizon saturate to one value,
  // and the quantization below would still set that edge's sector).
  if (t1 <= t0) return 0u;
  uint start = min((uint)(t0 * 32.f), 31u);
  uint end = (uint)ceil(t1 * 32.f);
  uint count = end > start ? end - start : 0u;
  uint bits = count >= 32u ? 0xFFFFFFFFu : ((1u << count) - 1u);
  return bits << start;
}

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  g_FullNormalT.GetDimensions(g_size.x, g_size.y);
  const int2 pixel = int2(vThreadID.xy);
  if (any(vThreadID.xy >= g_size)) return;
  const float2 pixel_size = 1.f / float2(g_size);

  // Depth edges (XeGTAO) for the spatial denoiser.
  float center_z = LinearDepth(pixel);
  {
    float4 edges = float4(LinearDepth(pixel + int2(-1, 0)), LinearDepth(pixel + int2(1, 0)),
                          LinearDepth(pixel + int2(0, -1)), LinearDepth(pixel + int2(0, 1)))
                   - center_z;
    float2 slopes = 0.5f * float2(edges.y - edges.x, edges.w - edges.z);
    float4 adjusted = edges + float4(slopes.x, -slopes.x, slopes.y, -slopes.y);
    edges = min(abs(edges), abs(adjusted));
    u_edges[pixel] = center_z > 0.f ? PackEdges(saturate(1.25f - edges / (center_z * 0.011f))) : 1.f;
  }

  if (center_z <= 0.f) {
    u_ao[pixel] = 1.f.xx;
    return;
  }

  uint frame = ((uint)cConstant0[4].x) & 63u;
  uint hilbert = (uint)(g_srcHilbertLUTT.Load(int3(uint2(pixel) & 63u, 0)).x * 65536.f);
  float2 noise = frac(float(hilbert + 288u * frame) * float2(0.754877687f, 0.569840312f) + 0.5f);

  float3 normal_raw = g_FullNormalT.Load(int3(pixel, 0)).xyz - 0.5f;
  float3 normal = normalize(float3(
      dot(m_ViewMatrix._m00_m01_m02, normal_raw),
      dot(m_ViewMatrix._m10_m11_m12, normal_raw),
      -dot(m_ViewMatrix._m20_m21_m22, normal_raw)));

  float2 uv = (float2(pixel) + 0.5f) * pixel_size;
  float pixel_z = center_z * 0.9992f;
  float3 position = ViewPosition(uv, pixel_z);
  float3 view_vec = normalize(-position);
  // Back facing normals bent towards the view; the bias keeps one exactly opposite from becoming zero.
  const float normal_dot_view = dot(normal, view_vec);
  if (normal_dot_view < 0.f) normal = normalize(normal + (1e-3f - normal_dot_view) * view_vec);

  float effect_radius = AoEffectRadius(cConstant0[0], pixel_z);
  float falloff_range = cConstant0[0].z * effect_radius;
  float falloff_mul = -1.f / falloff_range;
  float falloff_add = (1.f - cConstant0[0].z) * effect_radius / falloff_range + 1.f;
  float thickness = effect_radius * CUSTOM_AO_THICKNESS;
  bool use_material = LoadPyramid(pixel, 0u).y == 0.f;

  // Constants are for half resolution: a full resolution pixel is half as large.
  float screen_radius = effect_radius / (cConstant0[4].z * 0.5f * pixel_z);
  float visibility = saturate((20.f - screen_radius) * 0.005f) * 0.5f;
  float min_s = 1.3f / screen_radius;

  const uint quality = (uint)CUSTOM_AO_QUALITY;
  const uint slice_count = quality == 0u ? 4u : (quality == 1u ? 6u : (quality == 2u ? 8u : 9u));
  const uint step_count = quality == 0u ? 4u : (quality == 1u ? 6u : (quality == 2u ? 8u : 12u));
  const float thin_base = 1.f + cConstant0[1].w;

  [loop]
  for (uint slice = 0u; slice < slice_count; ++slice) {
    float phi = (float(slice) + noise.x) * (AO_PI / float(slice_count));
    float sin_phi, cos_phi;
    sincos(phi, sin_phi, cos_phi);
    float2 omega = float2(cos_phi, -sin_phi) * screen_radius;

    float3 direction = float3(cos_phi, sin_phi, 0.f);
    float3 ortho_direction = direction - dot(direction, view_vec) * view_vec;
    float3 axis = normalize(cross(ortho_direction, view_vec));
    float3 projected_normal = normal - axis * dot(normal, axis);
    float sign_n = sign(dot(ortho_direction, projected_normal));
    float projected_length = length(projected_normal);
    float cos_n = saturate(dot(projected_normal, view_vec) / max(projected_length, 1e-6f));
    float n = sign_n * FastACos(cos_n);
    float sin_n_s = sin(n);
    float cos_n_s = cos(n);

    uint occluded = 0u;

    [loop]
    for (uint step = 0u; step < step_count; ++step) {
      float step_noise = frac(noise.y + float(slice + step * slice_count) * 0.618034f);
      float s = (float(step) + step_noise) / float(step_count);
      s = pow(s, cConstant0[1].z) + min_s;
      float2 offset_px = round(s * omega);
      // Full res depth near the pixel, the game's half res mips further out (mip n+1 = half mip n).
      // Depth pyramid: mip by sample distance (XeGTAO), nearest mip, one fetch per sample.
      uint mip = (uint)clamp(log2(length(offset_px)) - 3.3f + 0.5f, 0.f, float(PYRAMID_MIPS - 1u));

      [unroll]
      for (int side = 0; side < 2; ++side) {
        float side_sign = side == 0 ? 1.f : -1.f;
        int2 sample_pixel = pixel + int2(side_sign * offset_px);
        float2 sample_uv = (float2(sample_pixel) + 0.5f) * pixel_size;
        float2 tap = LoadPyramid(sample_pixel, mip);
        float sample_z = tap.x;
        float3 delta = ViewPosition(sample_uv, sample_z) - position;

        float thin = thin_base;
        if (use_material) thin += tap.y;
        float weight = saturate(length(float3(delta.xy, delta.z * thin)) * falloff_mul + falloff_add);
        if (weight <= step_noise) continue;

        float front = FastACos(clamp(dot(normalize(delta), view_vec), -1.f, 1.f));
        float back = FastACos(clamp(dot(normalize(delta - view_vec * thickness), view_vec), -1.f, 1.f));
        float a = side == 0 ? front : -back;
        float b = side == 0 ? back : -front;
        occluded |= SectorMask(min(a, b), max(a, b), n);
      }
    }

    // Open sectors summed per run of consecutive open bits: the per sector differences of the
    // integral telescope, so each run needs only its two ends (was 33 evaluations per slice;
    // none when fully occluded, 2 when fully open).
    float open = 0.f;
    uint open_bits = ~occluded;
    [loop]
    while (open_bits != 0u) {
      const uint first = firstbitlow(open_bits);
      const uint closed_after = occluded & (0xFFFFFFFFu << first);
      const uint last = closed_after != 0u ? firstbitlow(closed_after) : 32u;
      open += SliceIntegral(n - AO_PI_HALF + AO_PI * float(last) / 32.f, n, cos_n_s, sin_n_s)
              - SliceIntegral(n - AO_PI_HALF + AO_PI * float(first) / 32.f, n, cos_n_s, sin_n_s);
      open_bits = (last >= 32u) ? 0u : (open_bits & (0xFFFFFFFFu << last));
    }

    visibility += lerp(projected_length, 1.f, 0.05f) * open;
  }

  visibility /= float(slice_count);
  visibility = pow(max(visibility, 1e-6f), cConstant0[4].y * CUSTOM_AO_STRENGTH);
  u_ao[pixel] = saturate(max(0.03f, visibility)).xx;
}
