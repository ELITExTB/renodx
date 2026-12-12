#ifndef SRC_GAMES_WHEREWINDSMEET_AO_CORTAO_HLSLI_
#define SRC_GAMES_WHEREWINDSMEET_AO_CORTAO_HLSLI_
// CORTAO (Circular Occluder Ray-Traced AO, Daniel Isheden, MIT, see cortao/LICENSE) inside the game's
// GTAO pass (0x697A4878): included by that shader after its resources, so the callbacks below read the
// game's textures and cbuffers directly. No prepass: every sample reads full resolution depth and
// normals and packs them like CORTAO's prepass would (CORTAO's mip selection is ignored). Random
// numbers from the game's blue noise (CORTAO_RANDOM_OVERRIDE, one line added to CORTAOMainPass.h). No occluder
// lookup table: the rays are tested analytically (CORTAO_OCCLUDER_LOOKUP_TABLE 0).
//
// Spaces: the game's GTAO works in G = (x, -y, z) of its view space (+z forward, y from the screen's
// v). CORTAO wants a view space looking down -z: C = (G.x, G.y, -G.z), normals alike.

#define CORTAO_HLSL 1
#define CORTAO_PERSPECTIVE_PROJECTION 1
#define CORTAO_SAMPLE_COUNT 16
#define CORTAO_RAY_COUNT 16
// Sample rotation (x) and radius dither (y) from the game's blue noise instead of CORTAO's white noise
// hash: TAA and the upscalers (FSR especially) resolve it to a much smoother result.
static uint2 g_cortao_random;
#define CORTAO_RANDOM_OVERRIDE g_cortao_random
#include "./cortao/CORTAOMainPass.h"

static float3 g_cortao_center_normal;
static float g_cortao_occlusion;

// tNormalAndID -> game view space normal G (towards the camera). Material ids as in the game's GTAO;
// id 9 (normal reconstructed from depth there) faces the camera.
float3 GameViewNormal(float4 normal_and_id) {
  const uint id = ((uint)round(normal_and_id.w * 255.f)) & 31u;
  float3 world;
  if (id == 7u || id == 17u || id == 4u || id == 18u || id == 14u || id == 2u) {
    const float2 e = normal_and_id.xy * 4.f - 2.f;
    const float f = dot(e, e);
    world = float3(e.x * sqrt(saturate(1.f - f * 0.25f)), 1.f - f * 0.5f, e.y * sqrt(saturate(1.f - f * 0.25f)));
    if (id == 2u) world.y = -world.y;
  } else if (id == 9u) {
    return float3(0.f, 0.f, -1.f);
  } else {
    world = normal_and_id.xyz * 2.007874011993408f - 1.f;
  }
  float3 view = float3(dot(cWorldToView[0].xyz, world), dot(cWorldToView[1].xyz, world), dot(cWorldToView[2].xyz, world));
  view.z = -abs(view.z);
  return normalize(view);
}

// G -> C. Back facing normals break CORTAO's normal encoding and tangent basis (divide by 1 + z).
float3 CortaoNormal(float3 game_normal) {
  float3 normal = float3(game_normal.xy, -game_normal.z);
  normal.z = max(normal.z, 0.05f);
  return normalize(normal);
}

cortao_half3 cortao_loadNormal(cortao_int2 pixelCoords) {
  return g_cortao_center_normal;
}

// Packed depth + normal of the pixel at texCoords, 0 outside the screen and for the sky.
cortao_uint cortao_samplePackedData(cortao_float2 texCoords, cortao_float mipmap) {
  if (any(texCoords < 0.f) || any(texCoords >= 1.f)) return 0u;
  uint2 depth_size;
  tDepthBufferLinear.GetDimensions(depth_size.x, depth_size.y);
  const float linear01 = tDepthBufferLinear.Load(int3(texCoords * float2(depth_size), 0)).x;
  if (linear01 > 0.9999989867210388f) return 0u;
  uint2 normal_size;
  tNormalAndID.GetDimensions(normal_size.x, normal_size.y);
  const float3 normal = CortaoNormal(GameViewNormal(tNormalAndID.Load(int3(texCoords * float2(normal_size), 0))));
  const uint mask = (1u << CORTAO_PACKED_NORMAL_BITS) - 1u;
  return (asuint(CameraInfo.y * linear01) & ~mask) | (cortao_encodeNormal(normal, 0.5f.xx) & mask);
}

void cortao_writeResult(cortao_int2 pixelCoords, cortao_half occlusion, cortao_half3 bentNormal,
                        cortao_half3x3 tangentSpaceTransform, cortao_uint rayBits) {
  g_cortao_occlusion = occlusion;
}

// Visibility (1 = open) of the pixel. game_normal: the GTAO pass's view normal (G).
float CortaoVisibility(float2 pixel, float3 game_normal) {
  g_cortao_center_normal = CortaoNormal(game_normal);
  g_cortao_occlusion = 1.f;

  // The game's blue noise lookup (as its GTAO) plus the golden ratio sequence over frames.
  const float2 blue_noise_uv = frac(pixel / cBlueNoisePixelSize.x) * cBlueNoisePixelSize.x * cBlueNoisePixelSize.y;
  const float2 blue_noise = frac(tBlueNoise2D.SampleLevel(sBlueNoise2D, blue_noise_uv, 0.f).xy + cGoldenRatioNoise);
  g_cortao_random = uint2(blue_noise * 4294967040.f);

  // dir = unproject.xy * uv + unproject.zw, position C = (dir * depth, -depth); see the GTAO pass:
  // x = cClipToView.x * (2u - 1) * depth, G.y = -cClipToView.y * (2v - 1) * depth.
  const float4 unproject = float4(2.f * cClipToView.x, -2.f * cClipToView.y, -cClipToView.x, cClipToView.y);
  const uint2 size = uint2(cRTSize.xy);
  const float max_apparent = abs(unproject.y) * 0.2f;  // at most 20% of the screen height

  // The game's radius: GTAO fades occluders out at distance^2 * cRadius.y * 300 / (cRadius.x * 10)^2 = 1.
  const float radius = 10.f * cRadius.x * rsqrt(max(300.f * cRadius.y, 1e-4f)) * CUSTOM_AO_RADIUS;

  CORTAOMainPassParameters params;
  params.packedResolution = size.x | (size.y << 16u);
  params.randomSeed = cortao_hash(asuint(cGoldenRatioNoise) * 0x9E3779B9u + 0x7F4A7C15u);
  params.normalBias = abs(unproject.x) / float(size.x) * 0.70710678f;
  params.radius = radius;
  params.unprojectParams = unproject;
  params.projectionParams = float4(1.f / unproject.x, 1.f / unproject.y, unproject.z / unproject.x, unproject.w / unproject.y);
  params.maxApparentCircleRadiusCoefficient = max_apparent * rsqrt(max_apparent * max_apparent + 1.f);
  params.mipBias = 0.f;
  params.inverseMaxSlopeCompensation = 1.f / 4.f;
  params.backfaceThreshold = 0.5f;
  params.backfaceBoost = 1.f;
  params._padding0 = 0u;
  params._padding1 = 0u;
  params._padding2 = 0u;

  cortao_mainPass(uint2(pixel), params);
  return g_cortao_occlusion;
}

#endif  // SRC_GAMES_WHEREWINDSMEET_AO_CORTAO_HLSLI_
