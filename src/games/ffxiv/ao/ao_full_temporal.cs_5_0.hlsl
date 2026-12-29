// Full resolution AO temporal filter, a port of the game's 0x595895C7 (reprojection with
// velocity, depth based disocclusion, variance clamp of the history).
// The result keeps the game's layout (x = y = AO, z = history weight, w = 0), except that y is the
// AO without sky occlusion: the light shaders read y (lighting/point_lights/*.hlsl), only the ambient light
// (the material shaders, x) is shaded by the sky. Without the mod's AO both channels are the same.
// Dispatched by the addon at the draw right after the game's temporal pass, so that pass's
// compute bindings are still in place: cConstant0 (b0), cConstant1 (b1), velocity (t0, s0),
// history sampler (s1), current and previous half res depth (t3/t4, s2/s3).
#include "./ao_full_common.hlsli"

cbuffer cConstant0 : register(b0) {
  float4 cConstant0[6] : packoffset(c0);   // [2] half res size/pixel size, [5].zw history uv scale
}

cbuffer cConstant1 : register(b1) {
  float4 cConstant1[2] : packoffset(c0);   // [0].xy jitter (half res pixels), [1] blend/clamp params
}

SamplerState g_VelocityBufferS_s : register(s0);
SamplerState g_HistoryS_s : register(s1);
SamplerState g_SamplerDepthS_s : register(s2);
SamplerState g_PrvDepthBufferS_s : register(s3);
Texture2D<float4> g_VelocityBufferT : register(t0);
Texture2D<float4> g_SamplerDepthT : register(t3);
Texture2D<float4> g_PrvDepthBufferT : register(t4);
Texture2D<float2> g_CurrentAOT : register(t22);      // mod: full res denoised AO (x with, y without sky)
Texture2D<float> g_SkyOcclusionT : register(t23);    // mod: half res sky occlusion, or unbound (sky_occlusion.hpp)
Texture2D<float4> g_HistoryT : register(t24);        // mod: previous full res result (unbound: none)
Texture2D<float4> g_CurrentBentT : register(t25);    // mod: full res denoised bent normal (unbound: off)
Texture2D<float4> g_HistoryBentT : register(t26);    // mod: previous full res bent normal (unbound: none)
StructuredBuffer<float4> g_BentViewToPrev : register(t27);  // mod: 3 rows of m_ViewToViewPrevMatrix (current -> prev view)
RWTexture2D<float4> u_result : register(u0);         // mod: full res result, see above
RWTexture2D<float4> u_bent_result : register(u1);    // mod: full res bent normal result (optional)

static uint2 g_size;
static uint2 g_sky_size;

float2 LoadAO(int2 p) {
  int3 texel = int3(clamp(p, int2(0, 0), int2(g_size) - 1), 0);
  float2 ao = g_CurrentAOT.Load(texel);
  if (g_sky_size.x != 0u) ao.x *= g_SkyOcclusionT.Load(int3((uint2(texel.xy) * g_sky_size) / g_size, 0));
  return ao;
}

float4 LoadBent(int2 p) {
  return g_CurrentBentT.Load(int3(clamp(p, int2(0, 0), int2(g_size) - 1), 0));
}

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  g_CurrentAOT.GetDimensions(g_size.x, g_size.y);
  g_SkyOcclusionT.GetDimensions(g_sky_size.x, g_sky_size.y);  // 0 when unbound
  if (any(vThreadID.xy >= g_size)) return;
  const int2 p = int2(vThreadID.xy);
  const float2 pixel_size = 1.f / float2(g_size);
  const float2 uv = (float2(p) + 0.5f) * pixel_size;

  float2 ao = LoadAO(p);
  // The game samples at the pixel corner (made for its half res AO); full res uses the center.
  float2 velocity = g_VelocityBufferT.SampleLevel(g_VelocityBufferS_s, uv, 0).xy;
  // The game measures motion in its half res pixels.
  float motion_weight = max(0.f, 1.f - length(velocity * cConstant0[2].xy) / 256.f);

  float2 prev_uv = uv + velocity;
  float current_depth = g_SamplerDepthT.GatherRed(g_SamplerDepthS_s, uv).x;
  float2 prev_depth_uv = (prev_uv + cConstant1[0].xy * cConstant0[2].zw) * cConstant0[5].zw;
  float prev_depth = g_PrvDepthBufferT.GatherRed(g_PrvDepthBufferS_s, prev_depth_uv).x - 0.001f;
  float valid = current_depth >= prev_depth ? 1.f : 0.f;
  float inside = all(prev_uv >= 0.f) && all(prev_uv < 1.f) ? 1.f : 0.f;

  float2 result;
  float history_weight;
  float temporal_blend = 0.f;
  float temporal_gamma = 0.f;
  bool use_history = false;
  uint2 history_size;
  g_HistoryT.GetDimensions(history_size.x, history_size.y);  // 0 when unbound
  if (history_size.x != 0u && valid * inside * motion_weight > 0.f) {
    // Own full res history, exactly the texture size (no uv scale).
    float3 history = g_HistoryT.SampleLevel(g_HistoryS_s, prev_uv, 0).xyz;

    // Variance clamp over the 3x3 neighborhood (the game does it in YCoCg of a gray value,
    // which reduces to this).
    float2 sum = 0.f, sum_sq = 0.f;
    [unroll] for (int y = -1; y <= 1; ++y) {
      [unroll] for (int x = -1; x <= 1; ++x) {
        float2 value = LoadAO(p + int2(x, y));
        sum += value;
        sum_sq += value * value;
      }
    }
    float2 mean = sum / 9.f;
    float2 sigma = sqrt(max(sum_sq / 9.f - mean * mean, 3e-7f));
    float gamma = motion_weight * motion_weight * (cConstant1[1].w - cConstant1[1].z) + cConstant1[1].z;
    float2 clamped = clamp(history.xy, mean - sigma * gamma, mean + sigma * gamma);

    // History confidence accumulates in z: w' = 1 / (2 - w * motion).
    float confidence = history.z * motion_weight;
    history_weight = saturate(1.f / (2.f - confidence));
    float blend = saturate(exp2(log2(max(cConstant1[1].x * confidence, 1e-20f)) * cConstant1[1].y));
    result = lerp(ao, clamped, blend);
    temporal_blend = blend;
    temporal_gamma = gamma;
    use_history = true;
  } else {
    result = (4.f * ao + LoadAO(p + int2(-1, -1)) + LoadAO(p + int2(-1, 1))
              + LoadAO(p + int2(1, 1)) + LoadAO(p + int2(1, -1))) * 0.125f;
    history_weight = 0.5f;
  }

  u_result[p] = float4(result, history_weight, 0.f);

  [branch]
  if (CUSTOM_AO_BENT_NORMALS > 0.f || CUSTOM_AO_SPECULAR_OCCLUSION > 0.f || CUSTOM_AO_DEBUG >= 5.5f) {
    uint2 bent_size;
    g_CurrentBentT.GetDimensions(bent_size.x, bent_size.y);
    if (bent_size.x != 0u) {
      const float4 cur = g_CurrentBentT.Load(int3(p, 0));
      uint2 bent_history_size;
      g_HistoryBentT.GetDimensions(bent_history_size.x, bent_history_size.y);
      uint cam_rows, cam_stride;
      g_BentViewToPrev.GetDimensions(cam_rows, cam_stride);
      float4 bent_out;
      if (use_history && bent_history_size.x != 0u && cam_rows >= 3u) {
        const float4 hist = g_HistoryBentT.SampleLevel(g_HistoryS_s, prev_uv, 0);
        // Rotate previous-frame bent normal from previous view space into current view space via
        // transpose(m_ViewToViewPrevMatrix's 3x3 rotation) before variance clamping.
        float3 hist_dir = hist.xyz * 2.f - 1.f;
        hist_dir = hist_dir.x * g_BentViewToPrev[0].xyz
                   + hist_dir.y * g_BentViewToPrev[1].xyz
                   + hist_dir.z * g_BentViewToPrev[2].xyz;
        const float hist_len_sq = dot(hist_dir, hist_dir);
        hist_dir = (hist_len_sq > 1e-6f ? hist_dir * rsqrt(hist_len_sq) : (cur.xyz * 2.f - 1.f));
        const float4 hist_reprojected = float4(hist_dir * 0.5f + 0.5f, hist.w);
        float4 bsum = 0.f.xxxx, bsum_sq = 0.f.xxxx;
        [unroll] for (int y = -1; y <= 1; ++y) {
          [unroll] for (int x = -1; x <= 1; ++x) {
            const float4 v = LoadBent(p + int2(x, y));
            bsum += v;
            bsum_sq += v * v;
          }
        }
        const float4 bmean = bsum / 9.f;
        const float4 bsigma = sqrt(max(bsum_sq / 9.f - bmean * bmean, 3e-7f));
        const float4 bclamped = clamp(hist_reprojected, bmean - bsigma * temporal_gamma, bmean + bsigma * temporal_gamma);
        bent_out = lerp(cur, bclamped, temporal_blend);
      } else {
        bent_out = (4.f * cur + LoadBent(p + int2(-1, -1)) + LoadBent(p + int2(-1, 1))
                    + LoadBent(p + int2(1, 1)) + LoadBent(p + int2(1, -1))) * 0.125f;
      }
      const float3 out_raw = bent_out.xyz * 2.f - 1.f;
      const float out_len_sq = dot(out_raw, out_raw);
      const float3 out_dir = (out_len_sq > 1e-6f ? out_raw * rsqrt(out_len_sq) : (cur.xyz * 2.f - 1.f));
      u_bent_result[p] = float4(out_dir * 0.5f + 0.5f, saturate(bent_out.w));
    }
  }
}
