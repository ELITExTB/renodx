// Full resolution spatial denoise (XeGTAO DenoisePass, as the game's 0x7E61645C / 0xD80B1E5E,
// one pixel per thread). Dispatched by the addon behind the game's AO main pass, so the XeGTAO
// constants are still bound at b1. Two channels: x the AO with CORTAO's sky occlusion, y without
// (read by the light shaders, see ao_full_temporal).
#include "./ao_full_common.hlsli"

cbuffer cConstant0 : register(b1) {
  float4 cConstant0[6] : packoffset(c0);
}

Texture2D<float2> g_SourceAOT : register(t22);
Texture2D<float> g_SourceEdgesT : register(t23);
Texture2D<float4> g_SourceBentT : register(t24);  // optional: view space bent normal * 0.5 + 0.5, w: open cone
RWTexture2D<float2> u_ao : register(u0);
RWTexture2D<float4> u_bent : register(u1);

static uint2 g_size;

float2 LoadAO(int2 p) {
  return g_SourceAOT.Load(int3(clamp(p, int2(0, 0), int2(g_size) - 1), 0));
}

float4 LoadBent(int2 p) {
  return g_SourceBentT.Load(int3(clamp(p, int2(0, 0), int2(g_size) - 1), 0));
}

float4 LoadEdges(int2 p) {
  return UnpackEdges(g_SourceEdgesT.Load(int3(clamp(p, int2(0, 0), int2(g_size) - 1), 0)));
}

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  g_SourceAOT.GetDimensions(g_size.x, g_size.y);
  if (any(vThreadID.xy >= g_size)) return;
  const int2 p = int2(vThreadID.xy);

#if AO_DENOISE_FINAL
  const float blur_beta = cConstant0[0].w;
#else
  const float blur_beta = cConstant0[0].w * 0.2f;
#endif

  float4 edges_c = LoadEdges(p);
  float4 edges_l = LoadEdges(p + int2(-1, 0));
  float4 edges_r = LoadEdges(p + int2(1, 0));
  float4 edges_t = LoadEdges(p + int2(0, -1));
  float4 edges_b = LoadEdges(p + int2(0, 1));

  // Symmetric edges, plus a little leak where the center is surrounded by edges.
  edges_c *= float4(edges_l.y, edges_r.x, edges_t.w, edges_b.z);
  float leak = saturate((4.f - 2.5f - dot(edges_c, 1.f.xxxx)) / (4.f - 2.5f)) * 0.5f;
  edges_c = saturate(edges_c + leak);

  const float diagonal = 0.425f;
  float weight_tl = diagonal * (edges_c.x * edges_l.z + edges_c.z * edges_t.x);
  float weight_tr = diagonal * (edges_c.z * edges_t.y + edges_c.y * edges_r.z);
  float weight_bl = diagonal * (edges_c.w * edges_b.x + edges_c.x * edges_l.w);
  float weight_br = diagonal * (edges_c.y * edges_r.w + edges_c.w * edges_b.y);

  float2 sum = blur_beta * LoadAO(p)
              + edges_c.x * LoadAO(p + int2(-1, 0)) + edges_c.y * LoadAO(p + int2(1, 0))
              + edges_c.z * LoadAO(p + int2(0, -1)) + edges_c.w * LoadAO(p + int2(0, 1))
              + weight_tl * LoadAO(p + int2(-1, -1)) + weight_tr * LoadAO(p + int2(1, -1))
              + weight_bl * LoadAO(p + int2(-1, 1)) + weight_br * LoadAO(p + int2(1, 1));
  float weight = blur_beta + dot(edges_c, 1.f.xxxx) + weight_tl + weight_tr + weight_bl + weight_br;

  u_ao[p] = sum / max(weight, 1e-4f);

  [branch]
  if (CUSTOM_AO_BENT_NORMALS > 0.f || CUSTOM_AO_SPECULAR_OCCLUSION > 0.f || CUSTOM_AO_DEBUG >= 5.5f) {
    uint2 bent_size;
    g_SourceBentT.GetDimensions(bent_size.x, bent_size.y);
    if (bent_size.x != 0u) {
      // Filter direction unweighted by openness (.w) so open neighbors do not overpower and flatten
      // strongly bent normals inside occluded corners; filter openness (.w) with the same weights.
      const float4 center = g_SourceBentT.Load(int3(p, 0));
      const float4 bent_sum = blur_beta * center
                              + edges_c.x * LoadBent(p + int2(-1, 0)) + edges_c.y * LoadBent(p + int2(1, 0))
                              + edges_c.z * LoadBent(p + int2(0, -1)) + edges_c.w * LoadBent(p + int2(0, 1))
                              + weight_tl * LoadBent(p + int2(-1, -1)) + weight_tr * LoadBent(p + int2(1, -1))
                              + weight_bl * LoadBent(p + int2(-1, 1)) + weight_br * LoadBent(p + int2(1, 1));
      const float4 bent_avg = bent_sum / max(weight, 1e-4f);
      const float3 dir_raw = bent_avg.xyz * 2.f - 1.f;
      const float dir_len_sq = dot(dir_raw, dir_raw);
      const float3 bent_dir = (dir_len_sq > 1e-6f ? dir_raw * rsqrt(dir_len_sq) : (center.xyz * 2.f - 1.f));
      u_bent[p] = float4(bent_dir * 0.5f + 0.5f, saturate(bent_avg.w));
    }
  }
}
