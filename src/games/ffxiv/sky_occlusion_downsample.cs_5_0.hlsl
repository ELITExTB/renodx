// Sky occlusion: one mip of the height map, the highest of the 2x2 texels below. Far horizon
// samples read coarse mips: cache friendly, and they close the gaps the coarse far cascades leave.
#include "./sky_occlusion_common.hlsli"

Texture2D<uint> g_FinerT : register(t20);
RWTexture2D<uint> u_coarser : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  uint2 size;
  u_coarser.GetDimensions(size.x, size.y);
  if (any(vThreadID.xy >= size)) return;
  const int2 p = int2(vThreadID.xy) * 2;
  u_coarser[vThreadID.xy] = max(max(g_FinerT.Load(int3(p, 0)), g_FinerT.Load(int3(p + int2(1, 0), 0))),
                                max(g_FinerT.Load(int3(p + int2(0, 1), 0)), g_FinerT.Load(int3(p + int2(1, 1), 0))));
}
