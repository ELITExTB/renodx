// Sky occlusion (large scale AO) from the top down height map of the sun shadow casters.
// Dispatched behind the game's AO main pass (0xB88AE7DF) like the full res AO, so its constants
// are still bound: cConstant0 (b1, depth unpack and uv -> view ray). b2 is the height map camera
// written by sky_occlusion_build (c22-c25 main view -> height map clip, c59 parameters).
//
// Per pixel: a horizon search in the height map in 8 directions from 1 m to the range. The sky
// visible above the highest horizon of a direction, cosine weighted for an upward surface, is
// 1 - sin^2(elevation); the directions are averaged. Samples start 1 m away so a character's own
// silhouette (head above the face, body above the feet) doesn't count as cover. The result is
// multiplied into the full res AO in its temporal pass, which also smooths the per pixel rotation.
#include "./ao_full_common.hlsli"
#include "./sky_occlusion_common.hlsli"

cbuffer cConstant0 : register(b1) {
  float4 cConstant0[6] : packoffset(c0);  // [1].xy depth unpack, [3] uv -> view ray
}

cbuffer SkyCamera : register(b2) {
  row_major float4x4 m_MainViewToHeightMap : packoffset(c22);
  float4 m_HeightMapParams : packoffset(c59);  // x half extent (m), y vertical range (m)
}

Texture2D<float4> g_FullDepthT : register(t20);  // full res hardware depth
Texture2D<float> g_HeightMapT : register(t28);   // depth below the top of the range, 0..1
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
  float3 clip = mul(m_MainViewToHeightMap, main_view).xyz;
  float2 map_uv = float2(0.5f + 0.5f * clip.x, 0.5f - 0.5f * clip.y);
  if (any(map_uv <= 0.f) || any(map_uv >= 1.f) || clip.z >= 1.f) {
    u_sky[p] = 1.f;
    return;
  }

  const float half_extent = m_HeightMapParams.x;
  const float range = m_HeightMapParams.y;
  const float max_distance = CUSTOM_SKY_OCCLUSION_RANGE;
  const float uv_per_meter = 0.5f / half_extent;
  const float pixel_below_top = saturate(clip.z) * range;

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
      int2 texel = int2((map_uv + direction * (distance * uv_per_meter)) * SKY_HEIGHT_MAP_SIZE);
      // Outside the map: no occluder (Load returns 0 = the top of the range there).
      if (any(texel < 0) || any(texel >= int(SKY_HEIGHT_MAP_SIZE))) continue;
      float occluder_below_top = g_HeightMapT.Load(int3(texel, 0)) * range;
      float height = pixel_below_top - occluder_below_top - SKY_HEIGHT_BIAS;
      if (height > 0.f) max_sin = max(max_sin, height * rsqrt(height * height + distance * distance));
    }
    visibility += 1.f - max_sin * max_sin;
  }
  visibility /= SKY_DIRECTIONS;

  u_sky[p] = lerp(1.f, visibility, saturate(CUSTOM_SKY_OCCLUSION));
}
