#ifndef SRC_GAMES_FFXIV_GI_COMMON_HLSLI_
#define SRC_GAMES_FFXIV_GI_COMMON_HLSLI_

#include "../shared.h"

// Screen space global illumination (gi.hpp). The passes run right before the game's background
// composite (0x3ED01E99) with its constant buffers rebound to the compute stage:
//   b0 g_CommonParameter: c0 m_RenderTarget, c1 m_Viewport (pixel -> clip: xy scale, zw offset),
//      c3.x scene color scale (the composite writes sqrt(color) * m_Misc2.x),
//   b1 g_CameraParameter as float4 rows (row major matrices, x = dot(row 0, v)).
// View space is the space of the game's g_SamplerViewPosition (t10 of the composite) and of
// m_ViewMatrix applied to the G-buffer's world normals.
cbuffer GiCommon : register(b0) {
  float4 gi_common[4];
}

cbuffer GiCamera : register(b1) {
  float4 gi_camera[59];
}

static const uint GI_VIEW = 0u;                  // m_ViewMatrix (3 rows)
static const uint GI_INVERSE_PROJECTION = 14u;   // m_InverseProjectionMatrix
static const uint GI_PROJECTION = 18u;           // m_ProjectionMatrix
static const uint GI_PROJECTION_PREV = 40u;      // m_ProjectionMatrixPrev
static const uint GI_VIEW_TO_VIEW_PREV = 52u;    // m_ViewToViewPrevMatrix (3 rows)

static const float GI_PI = 3.14159265f;
static const float GI_MAX_DISTANCE = 4000.f;  // beyond: sky or nothing, no GI

float4 GiTransform(uint first_row, float3 position) {
  const float4 v = float4(position, 1.f);
  return float4(dot(gi_camera[first_row], v), dot(gi_camera[first_row + 1u], v),
                dot(gi_camera[first_row + 2u], v), dot(gi_camera[first_row + 3u], v));
}

float3 GiViewNormal(float4 gbuffer) {
  const float3 world = gbuffer.xyz - 0.5f;
  return normalize(float3(dot(gi_camera[GI_VIEW].xyz, world), dot(gi_camera[GI_VIEW + 1u].xyz, world),
                          dot(gi_camera[GI_VIEW + 2u].xyz, world)));
}

// Clip space -> render target pixel (inverse of the lights' pixel * m_Viewport.xy + m_Viewport.zw).
float2 GiClipToPixel(float4 clip) {
  return (clip.xy / clip.w - gi_common[1].zw) / gi_common[1].xy;
}

float3 GiViewToPrevView(float3 position) {
  const float4 v = float4(position, 1.f);
  return float3(dot(gi_camera[GI_VIEW_TO_VIEW_PREV], v), dot(gi_camera[GI_VIEW_TO_VIEW_PREV + 1u], v),
                dot(gi_camera[GI_VIEW_TO_VIEW_PREV + 2u], v));
}

bool GiIsSurface(float3 position) {
  const float distance_squared = dot(position, position);  // no square root (SSR calls it per pixel visited)
  return distance_squared > 1e-6f && distance_squared < GI_MAX_DISTANCE * GI_MAX_DISTANCE;
}

// Reprojection check: how far last frame's view position at the reprojected pixel lies from where
// this frame's surface was last frame (both in last frame's view space), relative to a tolerance
// (> 1: another surface was there, e.g. the wall behind a thin branch, or the sky).
float GiReprojectionError(float3 previous_position, float3 expected) {
  if (!GiIsSurface(previous_position)) return 2.f;
  const float expected_distance = length(expected);
  return abs(length(previous_position) - expected_distance) / (0.05f + 0.02f * expected_distance);
}

// acos approximation (max error about 0.01 rad), as in ao_full_main.
float GiFastAcos(float x) {
  float result = -0.156583f * abs(x) + GI_PI * 0.5f;
  result *= sqrt(1.f - abs(x));
  return x >= 0.f ? result : GI_PI - result;
}

// View space normal <-> one uint (octahedral, 16 bits per axis) for the half res geometry buffer
// (an integer texture: as float bits some normals would be NaN or denormal patterns).
uint GiPackNormal(float3 n) {
  n /= abs(n.x) + abs(n.y) + abs(n.z);
  float2 e = n.xy;
  if (n.z < 0.f) e = (1.f - abs(n.yx)) * float2(n.x >= 0.f ? 1.f : -1.f, n.y >= 0.f ? 1.f : -1.f);
  const uint2 q = uint2(round(saturate(e * 0.5f + 0.5f) * 65535.f));
  return q.x | (q.y << 16u);
}

float3 GiUnpackNormal(uint packed) {
  const float2 e = float2(packed & 0xFFFFu, packed >> 16u) / 65535.f * 2.f - 1.f;
  float3 n = float3(e, 1.f - abs(e.x) - abs(e.y));
  const float t = saturate(-n.z);
  n.x += (n.x >= 0.f) ? -t : t;
  n.y += (n.y >= 0.f) ? -t : t;
  return normalize(n);
}

// Full res pixel a half res texel stands for (its lower right one, fixed: the history and the
// upsample need the same position every frame).
int2 GiFullPixel(uint2 half_pixel) {
  return int2(half_pixel * 2u + 1u);
}

#endif  // SRC_GAMES_FFXIV_GI_COMMON_HLSLI_
