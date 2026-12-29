// Camera only velocity for the motion blur (motion_blur.hpp). Dispatched by the addon right after
// the game's velocity pass 0x4C699FFE, whose constants and depth (t0) are still bound. That pass
// writes, per pixel, either the object velocity from G-buffer 4 (moving objects) or, for static
// pixels and the sky, the camera's reprojection; this pass writes the camera's reprojection for
// every pixel with the same formula, so the blur can separate the two (static pixels: identical).
#include "../shared.h"

cbuffer g_CameraParameter : register(b0) {
  float4 g_CameraParameter[59] : packoffset(c0);  // [48..51] m_ProjToProjPrevMatrix, [58] m_JitterVelocity
}

cbuffer g_ScreenParameter : register(b1) {
  float4 g_ScreenParameter[2] : packoffset(c0);  // [1].xy viewport size, [1].zw inverse viewport size
}

cbuffer g_VelocityParameter : register(b2) {
  float4 g_VelocityParameter : packoffset(c0);  // xy dynamic resolution scale
}

Texture2D<float4> sDepth : register(t0);
RWTexture2D<float2> u_camera_velocity : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  if (any(vThreadID.xy >= (uint2)g_ScreenParameter[1].xy)) return;

  float depth = sDepth.Load(int3(vThreadID.xy, 0)).x;
  float2 uv = (float2(vThreadID.xy) + 0.5f) * g_ScreenParameter[1].zw;
  float4 clip = float4(uv * float2(2.f, -2.f) + float2(-1.f, 1.f), depth <= 0.f ? 0.00001f : depth, 1.f);
  float2 previous = float2(dot(g_CameraParameter[48], clip), dot(g_CameraParameter[49], clip))
                    / dot(g_CameraParameter[51], clip);
  float2 velocity = (previous - clip.xy + g_CameraParameter[58].xy) * float2(0.5f, -0.5f);
  u_camera_velocity[vThreadID.xy] = velocity * g_VelocityParameter.xy;
}
