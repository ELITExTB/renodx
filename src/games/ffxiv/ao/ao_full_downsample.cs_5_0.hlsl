// Full res AO depth pyramid, mip n from mip n-1: XeGTAO depth MIP filter (weighted towards the
// nearest depth within the effect radius) for x, max of the thin compensation for y.
#include "./ao_full_common.hlsli"

cbuffer cConstant0 : register(b1) {
  float4 cConstant0[6] : packoffset(c0);
}

Texture2D<float2> g_SourceMipT : register(t25);
RWTexture2D<float2> u_mip : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  uint2 size, source_size;
  u_mip.GetDimensions(size.x, size.y);
  g_SourceMipT.GetDimensions(source_size.x, source_size.y);
  if (any(vThreadID.xy >= size)) return;

  const int2 max_p = int2(source_size) - 1;
  const int2 p = int2(vThreadID.xy) * 2;
  float2 s0 = g_SourceMipT.Load(int3(min(p, max_p), 0));
  float2 s1 = g_SourceMipT.Load(int3(min(p + int2(1, 0), max_p), 0));
  float2 s2 = g_SourceMipT.Load(int3(min(p + int2(0, 1), max_p), 0));
  float2 s3 = g_SourceMipT.Load(int3(min(p + int2(1, 1), max_p), 0));

  float4 d = float4(s0.x, s1.x, s2.x, s3.x);
  float max_depth = max(max(d.x, d.y), max(d.z, d.w));
  float effect_radius = 0.75f * cConstant0[0].x * cConstant0[0].y * CUSTOM_AO_RADIUS;
  float falloff_range = max(cConstant0[0].z * effect_radius, 1e-6f);
  float falloff_mul = -1.f / falloff_range;
  float falloff_add = (1.f - cConstant0[0].z) * effect_radius / falloff_range + 1.f;
  float4 w = saturate((max_depth - d) * falloff_mul + falloff_add);
  float depth = dot(w, d) / max(dot(w, 1.f.xxxx), 1e-6f);

  // y: the largest thin compensation, or in Thickness Mode Auto the foliage flag by weighted
  // majority (with the same weights as the depth, so foliage doesn't bleed onto walls behind it).
  float y = max(max(s0.y, s1.y), max(s2.y, s3.y));
  if (CUSTOM_AO_THICKNESS_MODE == 0.f) {
    const float4 foliage = float4(float4(s0.y, s1.y, s2.y, s3.y) > 0.5f);
    y = dot(w, foliage) >= 0.5f * dot(w, 1.f.xxxx) ? 1.f : 0.f;
  }
  u_mip[vThreadID.xy] = float2(depth, y);
}
