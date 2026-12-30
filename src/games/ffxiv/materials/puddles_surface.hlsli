#ifndef SRC_GAMES_FFXIV_PUDDLES_SURFACE_HLSLI_
#define SRC_GAMES_FFXIV_PUDDLES_SURFACE_HLSLI_

// The visible surface for the puddle passes behind the game's velocity pass 0x4C699FFE, whose camera
// (b0), screen size (b1) and depth (t0) are still bound.
cbuffer g_CameraParameter : register(b0) {
  float4 g_camera[59] : packoffset(c0);  // c3-c5 m_InverseViewMatrix, c14-c17 m_InverseProjectionMatrix,
                                         // c18-c21 m_ProjectionMatrix
}

cbuffer g_ScreenParameter : register(b1) {
  float4 g_ScreenParameter[2] : packoffset(c0);  // [1].xy viewport size, [1].zw inverse viewport size
}

Texture2D<float4> g_DepthT : register(t0);
Texture2D<float4> g_GBufferT : register(t20);

// The background's materials (G-buffer 0 .w holds the shader type): not characters, not sky, and not the
// fill draw 0x1E9355EB, which writes 224 where nothing was drawn.
bool IsBackground(int2 pixel) {
  const uint shader_type = uint(g_GBufferT.Load(int3(pixel, 0)).w * 255.f + 0.5f);
  return shader_type >= 128u && shader_type != 224u && g_DepthT.Load(int3(pixel, 0)).x > 0.f;
}

float3 ViewPosition(int2 pixel) {
  const float2 uv = (float2(pixel) + 0.5f) * g_ScreenParameter[1].zw;
  const float4 clip = float4(uv * float2(2.f, -2.f) + float2(-1.f, 1.f),
                             max(g_DepthT.Load(int3(pixel, 0)).x, 1e-5f), 1.f);
  return float3(dot(g_camera[14], clip), dot(g_camera[15], clip), dot(g_camera[16], clip)) / dot(g_camera[17], clip);
}

float3 WorldPosition(float3 view) {
  return float3(dot(g_camera[3], float4(view, 1.f)), dot(g_camera[4], float4(view, 1.f)),
                dot(g_camera[5], float4(view, 1.f)));
}

// Towards the neighbor on the same surface: the one closer in depth.
float3 SurfaceStep(int2 pixel, int2 offset, int2 size, float3 center) {
  const float3 next = ViewPosition(min(pixel + offset, size - 1)) - center;
  const float3 previous = center - ViewPosition(max(pixel - offset, 0));
  const bool has_next = all(pixel + offset < size);
  const bool has_previous = all(pixel >= offset);
  return (has_next && (!has_previous || abs(next.z) < abs(previous.z))) ? next : previous;
}

// World space normal of the pixel's triangle, y up (also of undersides, see IsUnderside), and the size
// of a pixel on it in meters.
float3 SurfaceNormal(int2 pixel, int2 size, float3 view, out float pixel_size) {
  // Farther apart in the distance, where the depth's precision is lower.
  const int neighbor = 1 + int(min(length(view) / 50.f, 3.f));
  const float3 step_x = SurfaceStep(pixel, int2(neighbor, 0), size, view);
  const float3 step_y = SurfaceStep(pixel, int2(0, neighbor), size, view);
  pixel_size = sqrt(max(dot(step_x, step_x), dot(step_y, step_y))) / neighbor;
  const float3 normal = cross(step_x, step_y);
  const float3 world = float3(dot(g_camera[3].xyz, normal), dot(g_camera[4].xyz, normal), dot(g_camera[5].xyz, normal));
  return world * ((world.y < 0.f ? -1.f : 1.f) * rsqrt(max(dot(world, world), 1e-20f)));
}

// A bridge or ceiling seen from below: no ground. By SurfaceNormal's normal and the way from the camera; only
// above the camera, on far ground the normal is too rough to tell.
bool IsUnderside(float3 normal, float3 from_camera) {
  return from_camera.y > 0.f && dot(normal, from_camera) > 0.f;
}

#endif  // SRC_GAMES_FFXIV_PUDDLES_SURFACE_HLSLI_
