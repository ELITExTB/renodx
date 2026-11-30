// Sky occlusion: builds the camera constants for the top down height map (sky_occlusion.hpp).
// Dispatched once per frame at the first sun cascade draw, with that draw's g_CameraParameter
// bound at b0. Writes a copy of it where only m_MainViewToProjectionMatrix (c22-c25) is replaced
// by an orthographic projection looking straight down, centered on the camera; the shadow casters
// redrawn with it write the highest occluder per texel into the height map. c59 (past the end of
// the game's struct) carries the height map parameters for the sky occlusion pass.
//
// Every camera constant buffer holds the main camera's view matrices (the casters' wind code goes
// main view -> world -> main view with them), so m_InverseViewMatrix is main view -> world here.
// FFXIV's world is y up.
#include "./sky_occlusion_common.hlsli"

cbuffer g_CameraParameter : register(b0) {
  float4 g_camera[59] : packoffset(c0);  // c3-c5 m_InverseViewMatrix (row major 3x4)
}

RWBuffer<float4> u_patched : register(u0);  // SKY_CAMERA_REGISTERS float4

[numthreads(64, 1, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  const uint index = vThreadID.x;
  if (index >= SKY_CAMERA_REGISTERS) return;

  const float4 inverse_view_x = g_camera[3];
  const float4 inverse_view_y = g_camera[4];
  const float4 inverse_view_z = g_camera[5];
  const float3 camera = float3(inverse_view_x.w, inverse_view_y.w, inverse_view_z.w);

  const float half_extent = SkyHalfExtent();
  // Snapped to whole texels: the casters land on the same texels while the camera moves.
  const float texel = 2.f * half_extent / SKY_HEIGHT_MAP_SIZE;
  const float2 center = floor(camera.xz / texel + 0.5f) * texel;
  const float top = camera.y + SKY_HEIGHT_ABOVE;
  const float range = SKY_HEIGHT_ABOVE + SKY_HEIGHT_BELOW;

  // clip.x = (x - cx) / e, clip.y = -(z - cz) / e (v grows with z), clip.z = (top - y) / range.
  // Casters above the top are flattened onto it by the game's max(z, 1e-5) (pancaking).
  float4 value;
  switch (index) {
    case 22u: value = float4(inverse_view_x.xyz, inverse_view_x.w - center.x) / half_extent; break;
    case 23u: value = -float4(inverse_view_z.xyz, inverse_view_z.w - center.y) / half_extent; break;
    case 24u: value = -float4(inverse_view_y.xyz, inverse_view_y.w - top) / range; break;
    case 25u: value = float4(0.f, 0.f, 0.f, 1.f); break;
    case 59u: value = float4(half_extent, range, 0.f, 1.f); break;
    default:  value = g_camera[index]; break;
  }
  u_patched[index] = value;
}
