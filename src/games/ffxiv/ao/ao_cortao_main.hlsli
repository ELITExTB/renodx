// CORTAO main pass on FFXIV (occlusion only, 16 rays, occluder lookup table), plus the depth edges
// for the mod's XeGTAO style denoiser. CORTAO_SAMPLE_COUNT is set by the permutation file.
// Dispatched behind the game's AO main pass (b0 camera, b1 XeGTAO constants still bound).
//
// Sky occlusion (sky_occlusion_horizons, t28/t29 bound while it is on): every ray the screen
// space misses is tested against the horizons of the height maps, so both occlusions share one
// bit mask (no double counting, the normal's hemisphere for free, and the denoisers smooth both).
// Rays below the horizontal see the ground, which only reflects the sky it gets itself: each open
// one adds the share the horizons take from flat ground here (expected value, not a random bit: no
// noise, and the mod outputs no bent normal), so ceilings and undersides under cover don't stay
// brighter than everything around them.
#include "./ao_cortao_common.hlsli"
#include "./sky_occlusion_common.hlsli"

#define CORTAO_RAY_COUNT 16
#define CORTAO_OCCLUDER_LOOKUP_TABLE 1
#include "./cortao/CORTAOMainPass.h"

Texture2D<float> g_PackedT : register(t26);           // R32_FLOAT packed data, 6 mips
Texture2D<float4> g_FullNormalT : register(t21);      // full res G-buffer normals
Texture3D<float> g_OccluderLutT : register(t27);      // 24x24x16 R16_UNORM
Texture2D<uint2> g_SkyHorizonsT : register(t28);      // half res, SkyHorizon (unbound: no sky occlusion)
Buffer<float4> g_SkyData : register(t29);
RWTexture2D<float2> u_ao : register(u0);  // x: AO with sky occlusion, y: without (light shaders)
RWTexture2D<float> u_edges : register(u1);
RWTexture2D<float4> u_bent : register(u2);  // mod: view space bent normal * 0.5 + 0.5, w: linear open cone (optional)

static uint2 g_size;
static float g_power;
static float g_center_z;
static bool g_write_bent;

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

// (cos, sin) of CORTAO's ray angles (ray * CORTAO_GOLDEN_ANGLE, CORTAOMainPass.h), for the sky test.
static const float2 SKY_RAY_DIRECTIONS[CORTAO_RAY_COUNT] = {
    float2(1.000000000f, 0.000000000f),
    float2(-0.737368878f, 0.675490294f),
    float2(0.087425725f, -0.996171041f),
    float2(0.608438861f, 0.793600751f),
    float2(-0.984713485f, -0.174181950f),
    float2(0.843755295f, -0.536728053f),
    float2(-0.259604305f, 0.965715074f),
    float2(-0.460907025f, -0.887448429f),
    float2(0.939321296f, 0.343038631f),
    float2(-0.924345556f, 0.381556408f),
    float2(0.423845995f, -0.905734273f),
    float2(0.299283864f, 0.954164120f),
    float2(-0.865211210f, -0.501407581f),
    float2(0.976675774f, -0.214719429f),
    float2(-0.575129429f, 0.818062430f),
    float2(-0.128510690f, -0.991708124f),
};

// atan2(y, x) in eighths of a turn, [0, 8): a polynomial for the arc tangent of the octant (max
// error 0.0025 of a 45 degree bin, about a tenth of a degree) instead of the full atan2.
float AzimuthEighths(float y, float x) {
  const float ax = abs(x);
  const float ay = abs(y);
  const float t = min(ax, ay) / max(max(ax, ay), 1e-12f);
  const float t2 = t * t;
  float a = t * (1.273069f + t2 * (-0.420549f + t2 * (0.229362f - 0.081882f * t2)));
  if (ay > ax) a = 2.f - a;
  if (x < 0.f) a = 4.f - a;
  if (y < 0.f) a = 8.f - a;
  return a;
}

// The rays the screen space left open, tested against the sky horizons: returns the combined
// occlusion (1 - occluded rays / 16), blended in by the strength and the far map's edge fade,
// plus the sky-occluded ray bitmask and blend amount for the bent normal.
float SkyOcclusion(int2 pixel, float occlusion, float3x3 tangent_space, uint ray_bits,
                   out uint sky_hit_bits, out float sky_amount) {
  sky_hit_bits = 0u;
  sky_amount = 0.f;
  // All rays hit in screen space: the result is the occlusion as it is.
  uint open_bits = ~ray_bits & ((1u << CORTAO_RAY_COUNT) - 1u);
  if (open_bits == 0u) return occlusion;
  uint2 half_size;
  g_SkyHorizonsT.GetDimensions(half_size.x, half_size.y);
  if (half_size.x == 0u) return occlusion;

  // Sky space position (x = world x, y = -world z) for the edge fade.
  const float4 c3 = cConstant0[3];
  const float2 uv = (float2(pixel) + 0.5f) / float2(g_size);
  const float4 main_view = float4((c3.xy * uv + c3.zw) * g_center_z, -g_center_z, 1.f);
  const float2 sky_xy = float2(dot(g_SkyData[SKY_DATA_MAIN_VIEW], main_view), dot(g_SkyData[SKY_DATA_MAIN_VIEW + 1u], main_view));
  const float2 far_uv = SkyMapUv(sky_xy, g_SkyData[SKY_DATA_FAR_MAP]);
  if (!InsideSkyMap(far_uv)) return occlusion;
  const float amount = saturate(CUSTOM_SKY_OCCLUSION) * SkyEdgeFade(far_uv);
  if (amount <= 0.f) return occlusion;

  // Half res texel: the sky pass searched at the top left pixel of each 2x2 block. Of the texel
  // this pixel belongs to and the next one on each axis, the one with the closest depth (the own
  // texel first, so it wins ties), so a foreground edge takes no background horizons (no halo the
  // depth aware denoiser would keep). The top left pixel is its own texel's search point: its
  // depth is the center's, so it wins without loading the others.
  const int2 base = pixel >> 1;
  int2 best = base;
  if (((pixel.x | pixel.y) & 1) != 0) {
    best = int2(-1, -1);
    float best_delta = 1e30f;
    [unroll]
    for (uint i = 0u; i < 4u; ++i) {
      const int2 candidate = min(base + int2(i & 1u, i >> 1u), int2(half_size) - 1);
      const float z = LinearDepth(candidate * 2);
      const float delta = abs(z - g_center_z);
      if (z > 0.f && delta < best_delta) {
        best = candidate;
        best_delta = delta;
      }
    }
    if (best.x < 0) return occlusion;
  }
  const uint2 horizons = g_SkyHorizonsT.Load(int3(best, 0));
  if ((horizons.x | horizons.y) == 0u) return occlusion;

  // CORTAO's rays sit at fixed elevations around the normal (the flattest at 10 degrees on flat
  // ground). Each ray tested here is moved randomly within its own ring (r^2 from i/16 to
  // (i + 1)/16, the same for all rays of the pixel), so low horizons count and on flat ground the
  // expected occluded share is exactly sin^2 of the horizon. Only the open rays are visited.
  const float azimuth_offset = SkyAzimuthOffset(uint2(best));
  const float jitter = float(cortao_hash(cortao_seed(uint2(pixel)) ^ CortaoFrameSeed()) >> 8u) * (1.f / 16777216.f);
  const float3x3 tangent_to_world = mul(tangent_space, (float3x3)m_ViewMatrix);  // m_ViewMatrix is orthonormal
  uint sky_hits = 0u;
  uint open_down = 0u;
  while (open_bits != 0u) {
    const uint ray = firstbitlow(open_bits);
    open_bits &= open_bits - 1u;
    const float r2 = (float(ray) + jitter) * (1.f / float(CORTAO_RAY_COUNT));
    const float r = sqrt(r2);
    const float3 world = mul(float3(SKY_RAY_DIRECTIONS[ray] * r, sqrt(max(0.f, 1.f - r2))), tangent_to_world);
    if (world.y <= 0.f) {
      ++open_down;
      continue;
    }
    float bin = AzimuthEighths(-world.z, world.x) - azimuth_offset;
    bin -= 8.f * floor(bin * 0.125f);
    const uint k = min((uint)bin, SKY_HORIZON_DIRECTIONS - 1u);
    const float horizon = lerp(SkyHorizon(horizons, k), SkyHorizon(horizons, (k + 1u) & 7u), frac(bin));
    if (world.y < horizon) {
      ++sky_hits;
      sky_hit_bits |= (1u << ray);
    }
  }
  float occluded = float(countbits(ray_bits) + sky_hits);
  if (open_down > 0u) {
    // Sky the ground around here gets: on flat ground each direction loses sin^2 of its horizon.
    float ground_occlusion = 0.f;
    [unroll]
    for (uint k = 0u; k < SKY_HORIZON_DIRECTIONS; ++k) {
      const float h = SkyHorizon(horizons, k);
      ground_occlusion += h * h;
    }
    occluded += float(open_down) * ground_occlusion * (1.f / float(SKY_HORIZON_DIRECTIONS));
  }
  sky_amount = amount;
  const float combined = 1.f - occluded * (1.f / float(CORTAO_RAY_COUNT));
  return lerp(occlusion, combined, amount);
}

void cortao_writeResult(cortao_int2 pixelCoords, cortao_half occlusion, cortao_half3 bentNormal,
                        cortao_half3x3 tangentSpaceTransform, cortao_uint rayBits) {
  uint sky_hit_bits = 0u;
  float sky_amount = 0.f;
  const float sky_ao = SkyOcclusion(pixelCoords, occlusion, (float3x3)tangentSpaceTransform, rayBits,
                                    sky_hit_bits, sky_amount);
  const float2 result = float2(sky_ao, occlusion);
  u_ao[pixelCoords] = saturate(max(0.03f, pow(max(result, 1e-6f), g_power)));

  if (!g_write_bent) return;
  const float3 geom_normal = float3(tangentSpaceTransform[2]);
  const uint full_mask = (1u << CORTAO_RAY_COUNT) - 1u;
  // CORTAOMainPass calls normalize(0) when all 16 rays hit: guard against NaN and fall back to the
  // geometric normal with openness 0.
  float3 bent_view = ((rayBits & full_mask) != full_mask && all(isfinite(bentNormal))
                      && dot(bentNormal, bentNormal) > 1e-4f)
                         ? normalize(float3(bentNormal))
                         : geom_normal;
  if (sky_hit_bits != 0u && sky_amount > 0.f) {
    const uint combined_bits = rayBits | sky_hit_bits;
    if ((combined_bits & full_mask) != full_mask) {
      float3 sky_bent_ts = 0.f.xxx;
      [unroll]
      for (uint i = 0u; i < CORTAO_RAY_COUNT; ++i) {
        if ((combined_bits & (1u << i)) == 0u) {
          sky_bent_ts += float3(cortao_rayDirection(i));
        }
      }
      const float sky_len_sq = dot(sky_bent_ts, sky_bent_ts);
      if (sky_len_sq > 1e-6f) {
        const float3 sky_bent_view = mul(sky_bent_ts * rsqrt(sky_len_sq), (float3x3)tangentSpaceTransform);
        const float3 blended = lerp(bent_view, sky_bent_view, sky_amount);
        const float blended_len_sq = dot(blended, blended);
        if (blended_len_sq > 1e-6f) {
          bent_view = blended * rsqrt(blended_len_sq);
        }
      }
    }
  }
  u_bent[pixelCoords] = float4(bent_view * 0.5f + 0.5f, saturate(sky_ao));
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
  g_write_bent = false;
  if (CUSTOM_AO_BENT_NORMALS > 0.f || CUSTOM_AO_SPECULAR_OCCLUSION > 0.f || CUSTOM_AO_DEBUG >= 5.5f) {
    uint2 bent_size;
    u_bent.GetDimensions(bent_size.x, bent_size.y);
    g_write_bent = bent_size.x != 0u;
  }
  // CORTAO is physically based: no extra contrast power like the game's XeGTAO (cConstant0[4].y,
  // which made flat ground grey). Strength 100% = the physical result.
  g_power = CUSTOM_AO_STRENGTH;

  // Depth edges (XeGTAO) for the denoiser.
  const int2 p = int2(pixel);
  float center_z = LinearDepth(p);
  g_center_z = center_z;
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
  if (g_write_bent) u_bent[pixel] = float4(0.5f, 0.5f, 1.f, 1.f);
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
