// Full res AO depth pyramid, mip 0: linear view depth (x) and the extra thin occluder compensation
// of the pixel's material (y), so the main pass needs one fetch per sample instead of a hardware
// depth unpack plus a G-buffer read. In Thickness Mode Auto (which has no thin compensation) y is
// instead the foliage flag: material category 7, which is grass and bushes (not tree leaves). Dispatched behind the game's AO main pass (constants at b1).
#include "./ao_full_common.hlsli"

cbuffer cConstant0 : register(b1) {
  float4 cConstant0[6] : packoffset(c0);
}

Texture2D<float4> g_FullDepthT : register(t20);    // full res hardware depth
Texture2D<float4> g_FullNormalT : register(t21);   // full res G-buffer, w = material
RWTexture2D<float2> u_pyramid : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  uint2 size;
  g_FullDepthT.GetDimensions(size.x, size.y);
  if (any(vThreadID.xy >= size)) return;
  const int3 p = int3(vThreadID.xy, 0);

  float device_depth = g_FullDepthT.Load(p).x;
  float z = clamp(cConstant0[1].x / (cConstant0[1].y - device_depth), 0.f, 65504.f);

  uint id = ((uint)(g_FullNormalT.Load(p).w * 255.f + 0.5f)) >> 5;
  float thin = id == 1u ? cConstant0[5].x : (id == 7u ? cConstant0[5].y : 0.f);

  if (CUSTOM_AO_THICKNESS_MODE == 0.f) thin = id == 7u ? 1.f : 0.f;  // Auto: foliage flag
  u_pyramid[vThreadID.xy] = float2(z, thin);
}
