#ifndef SRC_GAMES_FFXIV_PUDDLES_CAMERA_HLSLI_
#define SRC_GAMES_FFXIV_PUDDLES_CAMERA_HLSLI_

// The scene's camera and screen size: the constants of the game's velocity pass 0x4C699FFE (b0, b1), or with
// SCENE_CONSTANTS_REGISTER the addon's copy of both in one buffer (puddles.hpp, SCENE_CONSTANTS).
#ifdef SCENE_CONSTANTS_REGISTER
cbuffer SceneConstants : register(SCENE_CONSTANTS_REGISTER) {
  float4 g_camera[22] : packoffset(c0);
  float4 g_ScreenParameter[2] : packoffset(c22);
}
#else
cbuffer g_CameraParameter : register(b0) {
  float4 g_camera[59] : packoffset(c0);  // c3-c5 m_InverseViewMatrix, c14-c17 m_InverseProjectionMatrix,
                                         // c18-c21 m_ProjectionMatrix
}

cbuffer g_ScreenParameter : register(b1) {
  float4 g_ScreenParameter[2] : packoffset(c0);  // [1].xy viewport size, [1].zw inverse viewport size
}
#endif

// position: in pixels, as SV_Position.
float3 ViewPosition(float2 position, float depth) {
  const float2 uv = position * g_ScreenParameter[1].zw;
  const float4 clip = float4(uv * float2(2.f, -2.f) + float2(-1.f, 1.f), depth, 1.f);
  return float3(dot(g_camera[14], clip), dot(g_camera[15], clip), dot(g_camera[16], clip)) / dot(g_camera[17], clip);
}

float3 WorldPosition(float3 view) {
  return float3(dot(g_camera[3], float4(view, 1.f)), dot(g_camera[4], float4(view, 1.f)),
                dot(g_camera[5], float4(view, 1.f)));
}

// Clip space x, y and w of a point relative to the camera, in the world's axes.
float3 ClipPosition(float3 from_camera) {
  const float4 view = float4(from_camera.x * g_camera[3].xyz + from_camera.y * g_camera[4].xyz
                             + from_camera.z * g_camera[5].xyz, 1.f);
  return float3(dot(g_camera[18], view), dot(g_camera[19], view), dot(g_camera[21], view));
}

#endif  // SRC_GAMES_FFXIV_PUDDLES_CAMERA_HLSLI_
