// Full resolution spatial denoise (XeGTAO DenoisePass, as the game's 0x7E61645C / 0xD80B1E5E,
// one pixel per thread). Dispatched by the addon behind the game's AO main pass, so the XeGTAO
// constants are still bound at b0. Two channels, both the AO (the FFXIV mod keeps its sky
// occlusion in x; the benchmark mod has none, the layout stays shared).
#include "./ao_full_common.hlsli"

cbuffer cConstant0 : register(b0) {
  float4 cConstant0[6] : packoffset(c0);
}

Texture2D<float2> g_SourceAOT : register(t22);
Texture2D<float> g_SourceEdgesT : register(t23);
RWTexture2D<float2> u_ao : register(u0);

static uint2 g_size;

float2 LoadAO(int2 p) {
  return g_SourceAOT.Load(int3(clamp(p, int2(0, 0), int2(g_size) - 1), 0));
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
}
