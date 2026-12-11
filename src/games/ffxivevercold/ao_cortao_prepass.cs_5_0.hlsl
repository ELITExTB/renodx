// CORTAO prepass on FFXIV: packed linear depth + low precision spheremap normal, 6 mips in one
// pass (CORTAOPrepass.h logic with the game's depth linearization, mips by dithered pick).
// Dispatched behind the game's AO main pass (b0 camera, b1 XeGTAO constants still bound).
#include "./ao_cortao_common.hlsli"
#include "./cortao/CORTAOBase.h"

Texture2D<float4> g_FullDepthT : register(t20);   // full res hardware depth (1 = sky)
Texture2D<float4> g_FullNormalT : register(t21);  // full res G-buffer normals
RWTexture2D<float> u_mip0 : register(u0);
RWTexture2D<float> u_mip1 : register(u1);
RWTexture2D<float> u_mip2 : register(u2);
RWTexture2D<float> u_mip3 : register(u3);
RWTexture2D<float> u_mip4 : register(u4);
RWTexture2D<float> u_mip5 : register(u5);

void WritePacked(uint2 p, int mip, uint data) {
  float value = asfloat(data);
  if (mip == 0) u_mip0[p] = value;
  else if (mip == 1) u_mip1[p] = value;
  else if (mip == 2) u_mip2[p] = value;
  else if (mip == 3) u_mip3[p] = value;
  else if (mip == 4) u_mip4[p] = value;
  else u_mip5[p] = value;
}

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  uint2 resolution;
  g_FullDepthT.GetDimensions(resolution.x, resolution.y);
  uint2 pixel = vThreadID.xy;
  if (any(pixel >= resolution)) return;

  const uint seed_frame = CortaoFrameSeed();
  float device_depth = g_FullDepthT.Load(int3(pixel, 0)).x;

  uint packed = 0u;
  if (device_depth < 1.f) {
    float linear_depth = clamp(cConstant0[1].x / (cConstant0[1].y - device_depth), 1e-4f, 65504.f);
    float3 normal = CortaoViewNormal(g_FullNormalT.Load(int3(pixel, 0)).xyz);
    uint seed = cortao_hash(cortao_seed(pixel) + seed_frame);
    float2 dither = float2(cortao_unpack16(seed)) * (1.f / float(0xFFFFu));
    uint mask = (1u << CORTAO_PACKED_NORMAL_BITS) - 1u;
    packed = (asuint(linear_depth) & ~mask) | (cortao_encodeNormal(normal, dither) & mask);
  }
  WritePacked(pixel, 0, packed);

  [unroll]
  for (int mip = 1; mip < (int)CORTAO_MIPS; ++mip) {
    uint2 next = pixel >> 1u;
    uint2 dither = uint2(seed_frame, seed_frame) >> uint2(mip * 2, mip * 2 + 1);
    bool wrong_pixel = (((pixel.x ^ next.y ^ dither.x) | (pixel.y ^ next.x ^ dither.y)) & 1u) != 0u;
    pixel = next;
    resolution = max(resolution >> 1u, uint2(1u, 1u));
    if (wrong_pixel || any(pixel >= resolution)) return;
    WritePacked(pixel, mip, packed);
  }
}
