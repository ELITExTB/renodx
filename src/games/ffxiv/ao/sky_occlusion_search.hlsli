#ifndef SRC_GAMES_FFXIV_SKY_OCCLUSION_SEARCH_HLSLI_
#define SRC_GAMES_FFXIV_SKY_OCCLUSION_SEARCH_HLSLI_
// Horizon search in the height maps, shared by the sky passes (sky_occlusion for GT-VBAO and Vanilla Full,
// sky_occlusion_horizons for CORTAO). Dispatched behind the game's AO main pass, so its constants
// are still bound: cConstant0 (b1, depth unpack and uv -> view ray). t27 is the sky data written by
// sky_occlusion_build, t28/t29 the near and far height maps with their max mips.
//
// Half resolution, one thread per 2x2 pixels, at the top left one. Samples start 1 m away so a
// character's own silhouette (head above the face, body above the feet) doesn't count as cover,
// and grow exponentially to the range. Each step reads the near map while it is inside it, the far
// map beyond, at the mip whose texels are about an eighth of its distance: the max filtered mips
// keep the cover, and far steps stay cache friendly. Occluders inside the AO's radius are left to
// the screen space AO: the height map is 2.5D (bridges, branches and awnings become walls down to
// the ground), the screen space AO sees under them.
#include "./ao_full_common.hlsli"
#include "./sky_occlusion_common.hlsli"

cbuffer cConstant0 : register(b1) {
  float4 cConstant0[6] : packoffset(c0);  // [1].xy depth unpack, [3] uv -> view ray
}

Texture2D<float4> g_FullDepthT : register(t20);  // full res hardware depth
Buffer<float4> g_SkyData : register(t27);
Texture2D<uint> g_NearMapT : register(t28);      // EncodeSkyHeight, 0 = no caster; max mips
Texture2D<uint> g_FarMapT : register(t29);

static const float SKY_MIN_DISTANCE = 1.f;   // meters
static const float SKY_HEIGHT_BIAS = 0.5f;   // meters: the surface's own texels and gentle slopes

struct SkySearch {
  int2 p;              // full res pixel
  float3 pixel;        // sky space
  float2 far_uv;
  float pixel_height;  // above the bottom of the range
  float growth;        // log2 of the step factor
  float ao_radius_sq;
  // The sky data the steps need, loaded once per pixel.
  float4 near_map;
  float4 far_map;
  float range;
  float near_mip_bias;  // log2 of 8 texels in meters: a step reads mip floor(log2(distance) - bias)
  float far_mip_bias;
};

// False for the sky and pixels outside the far map (no sky occlusion).
bool BeginSkySearch(uint2 half_pixel, uint steps, out SkySearch search) {
  uint2 size;
  g_FullDepthT.GetDimensions(size.x, size.y);
  search = (SkySearch)0;
  search.p = min(int2(half_pixel) * 2, int2(size) - 1);

  float device_depth = g_FullDepthT.Load(int3(search.p, 0)).x;
  float z = cConstant0[1].x / (cConstant0[1].y - device_depth);
  if (!(z > 0.f && z < 60000.f)) return false;  // sky

  // The AO's view space has z forward, the game's main view looks down -z.
  float2 uv = (float2(search.p) + 0.5f) / float2(size);
  float4 main_view = float4((cConstant0[3].xy * uv + cConstant0[3].zw) * z, -z, 1.f);
  search.pixel = mul(LoadSkyMatrix(g_SkyData, SKY_DATA_MAIN_VIEW), main_view).xyz;
  search.far_uv = SkyMapUv(search.pixel.xy, g_SkyData[SKY_DATA_FAR_MAP]);
  if (!InsideSkyMap(search.far_uv) || search.pixel.z >= 1.f) return false;

  search.near_map = g_SkyData[SKY_DATA_NEAR_MAP];
  search.far_map = g_SkyData[SKY_DATA_FAR_MAP];
  search.range = g_SkyData[SKY_DATA_PARAMS].x;
  search.near_mip_bias = log2(8.f * 2.f * search.near_map.z / SKY_HEIGHT_MAP_SIZE);
  search.far_mip_bias = log2(8.f * 2.f * search.far_map.z / SKY_HEIGHT_MAP_SIZE);
  search.pixel_height = (1.f - saturate(search.pixel.z)) * search.range;
  search.growth = log2(CUSTOM_SKY_OCCLUSION_RANGE / SKY_MIN_DISTANCE) / steps;

  float ao_radius = AoEffectRadius(cConstant0[0], z);
  if (CUSTOM_AO_MODE == 2.f) {  // CORTAO also limits the radius on screen (CORTAOMainPass.h)
    const float max_apparent = abs(cConstant0[3].y) * 0.2f;
    ao_radius = min(ao_radius, z * max_apparent * rsqrt(max_apparent * max_apparent + 1.f));
  }
  search.ao_radius_sq = ao_radius * ao_radius;
  return true;
}

// log2_distance - mip_bias: log2 of the distance in units of 8 texels (SkySearch).
uint LoadSkyMap(Texture2D<uint> map, float2 uv, float log2_texels) {
  const uint mip = (uint)clamp(floor(log2_texels), 0.f, float(SKY_HEIGHT_MAP_MIPS - 1u));
  return map.Load(int3(int2(uv * (SKY_HEIGHT_MAP_SIZE / float(1u << mip))), mip));
}

// Sine of the highest occluder's elevation in a sky space direction (0: none). noise jitters the
// steps.
float SkyHorizonSine(SkySearch search, float2 direction, float noise, uint steps) {
  float max_sin = 0.f;
  for (uint s = 0u; s < steps; ++s) {
    // log2 of the distance (log2(SKY_MIN_DISTANCE) is a constant): the mip without another log2.
    const float log2_distance = log2(SKY_MIN_DISTANCE) + (s + frac(noise + s * 0.618034f)) * search.growth;
    const float distance = exp2(log2_distance);
    const float2 sample_xy = search.pixel.xy + direction * distance;
    const float2 near_uv = SkyMapUv(sample_xy, search.near_map);
    uint encoded = 0u;
    if (InsideSkyMap(near_uv)) {
      encoded = LoadSkyMap(g_NearMapT, near_uv, log2_distance - search.near_mip_bias);
    } else {
      const float2 far_uv = SkyMapUv(sample_xy, search.far_map);
      if (InsideSkyMap(far_uv)) encoded = LoadSkyMap(g_FarMapT, far_uv, log2_distance - search.far_mip_bias);
    }
    if (encoded == 0u) continue;  // no caster (or outside both maps)
    float height = DecodeSkyHeight(encoded) * search.range - search.pixel_height;
    if (distance * distance + height * height < search.ao_radius_sq) continue;
    height -= SKY_HEIGHT_BIAS;
    if (height > 0.f) max_sin = max(max_sin, height * rsqrt(height * height + distance * distance));
  }
  return max_sin;
}

#endif  // SRC_GAMES_FFXIV_SKY_OCCLUSION_SEARCH_HLSLI_
