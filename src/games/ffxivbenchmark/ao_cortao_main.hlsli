// CORTAO main pass on FFXIV (occlusion only, 16 rays, occluder lookup table), plus the depth edges
// for the mod's XeGTAO style denoiser. CORTAO_SAMPLE_COUNT is set by the permutation file.
// Dispatched behind the game's AO main pass (b0 XeGTAO constants still bound).
// The FFXIV mod also tests the open rays against its sky occlusion; the benchmark has none.
#include "./ao_cortao_common.hlsli"

#define CORTAO_RAY_COUNT 16
#define CORTAO_OCCLUDER_LOOKUP_TABLE 1
#include "./cortao/CORTAOMainPass.h"

Texture2D<float> g_PackedT : register(t26);           // R32_FLOAT packed data, 6 mips
Texture2D<float4> g_FullNormalT : register(t21);      // full res G-buffer normals
Texture3D<float> g_OccluderLutT : register(t27);      // 24x24x16 R16_UNORM
RWTexture2D<float2> u_ao : register(u0);  // x, y: AO (the same, see ao_full_denoise)
RWTexture2D<float> u_edges : register(u1);

static uint2 g_size;
static float g_power;

cortao_half3 cortao_loadNormal(cortao_int2 pixelCoords) {
  return CortaoViewNormal(g_FullNormalT.Load(int3(pixelCoords, 0)).xyz);
}

// Point sampling, nearest mip, border 0 (SampleLevel with a point/border sampler).
cortao_uint cortao_samplePackedData(cortao_float2 texCoords, cortao_float mipmap) {
  uint mip = (uint)clamp(floor(mipmap + 0.5f), 0.f, float(CORTAO_MIPS - 1u));
  uint2 size = max(g_size >> mip, uint2(1u, 1u));
  float2 coords = floor(texCoords * float2(size));
  if (any(coords < 0.f) || any(coords >= float2(size))) return 0u;
  return asuint(g_PackedT.Load(int3(int2(coords), mip)));
}

// Point sampling with clamp to edge.
cortao_uint cortao_sampleOccluderLookupTable(cortao_float3 texCoords) {
  int3 coords = clamp(int3(floor(texCoords * float3(24.f, 24.f, 16.f))), int3(0, 0, 0), int3(23, 23, 15));
  return (uint)(g_OccluderLutT.Load(int4(coords, 0)) * 65535.f + 0.5f);
}

float LinearDepth(int2 p) {
  p = clamp(p, int2(0, 0), int2(g_size) - 1);
  return asfloat(asuint(g_PackedT.Load(int3(p, 0))));
}

void cortao_writeResult(cortao_int2 pixelCoords, cortao_half occlusion, cortao_half3 bentNormal,
                        cortao_half3x3 tangentSpaceTransform, cortao_uint rayBits) {
  const float ao = saturate(max(0.03f, pow(max(float(occlusion), 1e-6f), g_power)));
  u_ao[pixelCoords] = float2(ao, ao);
}

uint2 Deinterleave(uint index) {
  uint2 p = uint2(index, index) >> uint2(0, 1);
  p &= 0x5555u;
  p = (p ^ (p >> 1u)) & 0x3333u;
  p = (p ^ (p >> 2u)) & 0x0f0fu;
  p = (p ^ (p >> 4u)) & 0x00ffu;
  return p;
}

[numthreads(16, 16, 1)]
void main(uint3 group_id : SV_GroupID, uint local_index : SV_GroupIndex) {
  g_FullNormalT.GetDimensions(g_size.x, g_size.y);
  const uint2 pixel = group_id.xy * 16u + Deinterleave(local_index);
  if (any(pixel >= g_size)) return;
  // CORTAO is physically based: no extra contrast power like the game's XeGTAO (cConstant0[4].y,
  // which made flat ground grey). Strength 100% = the physical result.
  g_power = CUSTOM_AO_STRENGTH;

  // Depth edges (XeGTAO) for the denoiser.
  const int2 p = int2(pixel);
  float center_z = LinearDepth(p);
  {
    float4 edges = float4(LinearDepth(p + int2(-1, 0)), LinearDepth(p + int2(1, 0)),
                          LinearDepth(p + int2(0, -1)), LinearDepth(p + int2(0, 1)))
                   - center_z;
    float2 slopes = 0.5f * float2(edges.y - edges.x, edges.w - edges.z);
    float4 adjusted = edges + float4(slopes.x, -slopes.x, slopes.y, -slopes.y);
    edges = min(abs(edges), abs(adjusted));
    u_edges[pixel] = center_z > 0.f ? PackEdges(saturate(1.25f - edges / (center_z * 0.011f))) : 1.f;
  }

  u_ao[pixel] = 1.f.xx;  // sky, overwritten by cortao_writeResult otherwise
  if (center_z <= 0.f) return;

  // Parameters (CORTAOParameters.h populateMainPassParameters) from the game's XeGTAO constants:
  // view ray = c3.xy * uv + c3.zw, so the projection back is uv = (ray - c3.zw) / c3.xy.
  const float4 c3 = cConstant0[3];
  const float max_screenspace_radius_height_ratio = 0.2f;
  float max_apparent = abs(c3.y) * max_screenspace_radius_height_ratio;

  float radius = AoEffectRadius(cConstant0[0], center_z);

  CORTAOMainPassParameters params;
  params.packedResolution = g_size.x | (g_size.y << 16u);
  params.randomSeed = CortaoFrameSeed();
  params.normalBias = abs(c3.x) / float(g_size.x) * 0.70710678f;
  params.radius = radius;
  params.unprojectParams = c3;
  params.projectionParams = float4(1.f / c3.x, 1.f / c3.y, c3.z / c3.x, c3.w / c3.y);
  params.maxApparentCircleRadiusCoefficient = max_apparent * rsqrt(max_apparent * max_apparent + 1.f);
  params.mipBias = log2(float(g_size.y) / abs(c3.y)) - 4.f;
  params.inverseMaxSlopeCompensation = 1.f / max(CUSTOM_AO_SLOPE_COMP, 1.f);
  params.backfaceThreshold = 0.5f;
  params.backfaceBoost = saturate(CUSTOM_AO_BACKFACE_BOOST);
  params._padding0 = 0u;
  params._padding1 = 0u;
  params._padding2 = 0u;

  cortao_mainPass(pixel, params);
}
