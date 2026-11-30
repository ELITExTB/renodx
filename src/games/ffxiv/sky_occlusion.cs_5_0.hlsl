// Sky occlusion (large scale AO) from the top down height map of the sun shadow casters.
// Dispatched behind the game's AO main pass (0xB88AE7DF) like the full res AO, so its constants
// are still bound: cConstant0 (b1, depth unpack and uv -> view ray). t27 is the sky data written by
// sky_occlusion_build, t28 the height map with its max mips (sky_occlusion_scatter/_downsample).
//
// Per pixel: a horizon search in the height map in 8 directions from 1 m to the range. The sky
// visible above the highest horizon of a direction, cosine weighted for an upward surface, is
// 1 - sin^2(elevation); the directions are averaged. Samples start 1 m away so a character's own
// silhouette (head above the face, body above the feet) doesn't count as cover. The result is
// multiplied into the full res AO in its temporal pass, which also smooths the per pixel rotation.
// Each step reads the mip whose texels are about an eighth of its distance: the max filtered mips
// keep the cover, and far steps stay cache friendly.
#include "./ao_full_common.hlsli"
#include "./sky_occlusion_common.hlsli"

cbuffer cConstant0 : register(b1) {
  float4 cConstant0[6] : packoffset(c0);  // [1].xy depth unpack, [3] uv -> view ray
}

Texture2D<float4> g_FullDepthT : register(t20);  // full res hardware depth
Buffer<float4> g_SkyData : register(t27);
Texture2D<uint> g_HeightMapT : register(t28);    // EncodeSkyHeight, 0 = no caster; max mips
RWTexture2D<float> u_sky : register(u0);

static const uint SKY_DIRECTIONS = 8u;
static const uint SKY_STEPS = 6u;
static const float SKY_MIN_DISTANCE = 1.f;   // meters
static const float SKY_HEIGHT_BIAS = 0.5f;   // meters: the surface's own texels and gentle slopes

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  uint2 size;
  g_FullDepthT.GetDimensions(size.x, size.y);
  if (any(vThreadID.xy >= size)) return;
  const int2 p = int2(vThreadID.xy);

  float device_depth = g_FullDepthT.Load(int3(p, 0)).x;
  float z = cConstant0[1].x / (cConstant0[1].y - device_depth);
  if (!(z > 0.f && z < 60000.f)) {  // sky
    u_sky[p] = 1.f;
    return;
  }

  // The AO's view space has z forward, the game's main view looks down -z.
  float2 uv = (float2(p) + 0.5f) / float2(size);
  float4 main_view = float4((cConstant0[3].xy * uv + cConstant0[3].zw) * z, -z, 1.f);
  float3 clip = mul(LoadSkyMatrix(g_SkyData, SKY_DATA_MAIN_VIEW), main_view).xyz;
  float2 map_uv = float2(0.5f + 0.5f * clip.x, 0.5f - 0.5f * clip.y);
  if (any(map_uv <= 0.f) || any(map_uv >= 1.f) || clip.z >= 1.f) {
    u_sky[p] = 1.f;
    return;
  }

  const float4 params = g_SkyData[SKY_DATA_PARAMS];
  const float half_extent = params.x;
  const float range = params.y;
  const float max_distance = CUSTOM_SKY_OCCLUSION_RANGE;
  const float uv_per_meter = 0.5f / half_extent;
  const float meters_per_texel = 2.f * half_extent / SKY_HEIGHT_MAP_SIZE;
  const float pixel_height = (1.f - saturate(clip.z)) * range;  // above the bottom of the range

  // Interleaved gradient noise, new every frame: rotates the directions and jitters the steps.
  float noise = frac(52.9829189f * frac(dot(float2(p) + 5.588238f * CUSTOM_FRAME_INDEX,
                                            float2(0.06711056f, 0.00583715f))));
  float growth = log2(max_distance / SKY_MIN_DISTANCE) / SKY_STEPS;

  float visibility = 0.f;
  [unroll]
  for (uint d = 0u; d < SKY_DIRECTIONS; ++d) {
    float angle = (d + noise) * (2.f * AO_PI / SKY_DIRECTIONS);
    float2 direction = float2(cos(angle), sin(angle));
    float max_sin = 0.f;
    [unroll]
    for (uint s = 0u; s < SKY_STEPS; ++s) {
      float distance = SKY_MIN_DISTANCE * exp2((s + frac(noise + s * 0.618034f)) * growth);
      float2 sample_uv = map_uv + direction * (distance * uv_per_meter);
      if (any(sample_uv < 0.f) || any(sample_uv >= 1.f)) continue;  // outside the map: no cover
      uint mip = (uint)clamp(floor(log2(distance / (8.f * meters_per_texel))), 0.f, float(SKY_HEIGHT_MAP_MIPS - 1u));
      uint encoded = g_HeightMapT.Load(int3(int2(sample_uv * (SKY_HEIGHT_MAP_SIZE / float(1u << mip))), mip));
      if (encoded == 0u) continue;
      float height = DecodeSkyHeight(encoded) * range - pixel_height - SKY_HEIGHT_BIAS;
      if (height > 0.f) max_sin = max(max_sin, height * rsqrt(height * height + distance * distance));
    }
    visibility += 1.f - max_sin * max_sin;
  }
  visibility /= SKY_DIRECTIONS;

  u_sky[p] = lerp(1.f, visibility, saturate(CUSTOM_SKY_OCCLUSION));
}
