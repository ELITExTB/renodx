#ifndef SRC_GAMES_FFXIV_AO_CORTAO_COMMON_HLSLI_
#define SRC_GAMES_FFXIV_AO_CORTAO_COMMON_HLSLI_
// CORTAO (Circular Occluder Ray-Traced AO, Daniel Isheden, MIT, see cortao/LICENSE) on FFXIV.
// Shader Model 5 workaround from the CORTAO readme: the packed data buffer is R32_FLOAT
// (asuint/asfloat), the occluder lookup table is R16_UNORM. Point sampling with border/clamp
// is done with Load, so no own samplers are needed.
//
// Spaces: the game's view space (as XeGTAO) is position = (ray(uv) * z, z) with +z forward.
// CORTAO wants a right handed view space looking down -z: (x, y, -z). Normals are flipped alike.
#include "./ao_full_common.hlsli"

#define CORTAO_HLSL 1
#define CORTAO_PERSPECTIVE_PROJECTION 1

cbuffer g_CameraParameter : register(b0) {
  row_major float3x4 m_ViewMatrix : packoffset(c0);
}

// XeGTAO constants of the game's AO main pass, see ao_full_main.
cbuffer cConstant0 : register(b1) {
  float4 cConstant0[6] : packoffset(c0);
}

static const uint CORTAO_MIPS = 6u;

// Game G-buffer normal (world, +0.5) -> CORTAO view space.
float3 CortaoViewNormal(float3 gbuffer) {
  float3 n = gbuffer - 0.5f;
  float3 view = float3(dot(m_ViewMatrix._m00_m01_m02, n), dot(m_ViewMatrix._m10_m11_m12, n),
                       -dot(m_ViewMatrix._m20_m21_m22, n));  // game view space (+z forward)
  view.z = -view.z;                                           // CORTAO view space (-z forward)
  // Back facing normals (two sided foliage): CORTAO's normal encoding and tangent basis divide by
  // 1 + z, which is 0 at z = -1. Turned towards the camera like the GT-VBAO path does.
  view = normalize(view);
  view.z = max(view.z, 0.05f);
  return normalize(view);
}

uint CortaoFrameSeed() {
  uint frame = ((uint)cConstant0[4].x) & 1023u;
  uint n = frame * 0x9E3779B9u + 0x7F4A7C15u;
  return n * (n ^ (n >> 15u));
}

#endif  // SRC_GAMES_FFXIV_AO_CORTAO_COMMON_HLSLI_
