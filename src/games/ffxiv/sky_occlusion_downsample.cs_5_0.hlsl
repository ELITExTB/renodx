// Sky occlusion: the max mips 1-5 of a height map in one pass, each the highest of the 2x2 texels
// below. Far horizon samples read coarse mips: cache friendly, and they close the gaps the coarse
// far cascades leave. One group per 32x32 texels of mip 0 (the map size is a multiple of 32),
// the levels in group shared memory instead of a dispatch and a round trip per mip.
#include "./sky_occlusion_common.hlsli"

Texture2D<uint> g_Mip0T : register(t20);
RWTexture2D<uint> u_mip1 : register(u0);
RWTexture2D<uint> u_mip2 : register(u1);
RWTexture2D<uint> u_mip3 : register(u2);
RWTexture2D<uint> u_mip4 : register(u3);
RWTexture2D<uint> u_mip5 : register(u4);

groupshared uint gs_mip1[16][16];
groupshared uint gs_mip2[8][8];
groupshared uint gs_mip3[4][4];
groupshared uint gs_mip4[2][2];

uint Max4(uint a, uint b, uint c, uint d) {
  return max(max(a, b), max(c, d));
}

[numthreads(16, 16, 1)]
void main(uint3 group_id : SV_GroupID, uint3 thread : SV_GroupThreadID) {
  const uint2 t = thread.xy;
  const int2 p = int2(group_id.xy * 32u + t * 2u);
  const uint mip1 = Max4(g_Mip0T.Load(int3(p, 0)), g_Mip0T.Load(int3(p + int2(1, 0), 0)),
                         g_Mip0T.Load(int3(p + int2(0, 1), 0)), g_Mip0T.Load(int3(p + int2(1, 1), 0)));
  u_mip1[group_id.xy * 16u + t] = mip1;
  gs_mip1[t.y][t.x] = mip1;
  GroupMemoryBarrierWithGroupSync();

  if (all(t < 8u)) {
    const uint2 q = t * 2u;
    const uint mip2 = Max4(gs_mip1[q.y][q.x], gs_mip1[q.y][q.x + 1u], gs_mip1[q.y + 1u][q.x], gs_mip1[q.y + 1u][q.x + 1u]);
    u_mip2[group_id.xy * 8u + t] = mip2;
    gs_mip2[t.y][t.x] = mip2;
  }
  GroupMemoryBarrierWithGroupSync();

  if (all(t < 4u)) {
    const uint2 q = t * 2u;
    const uint mip3 = Max4(gs_mip2[q.y][q.x], gs_mip2[q.y][q.x + 1u], gs_mip2[q.y + 1u][q.x], gs_mip2[q.y + 1u][q.x + 1u]);
    u_mip3[group_id.xy * 4u + t] = mip3;
    gs_mip3[t.y][t.x] = mip3;
  }
  GroupMemoryBarrierWithGroupSync();

  if (all(t < 2u)) {
    const uint2 q = t * 2u;
    const uint mip4 = Max4(gs_mip3[q.y][q.x], gs_mip3[q.y][q.x + 1u], gs_mip3[q.y + 1u][q.x], gs_mip3[q.y + 1u][q.x + 1u]);
    u_mip4[group_id.xy * 2u + t] = mip4;
    gs_mip4[t.y][t.x] = mip4;
  }
  GroupMemoryBarrierWithGroupSync();

  if (all(t == 0u)) {
    u_mip5[group_id.xy] = Max4(gs_mip4[0][0], gs_mip4[0][1], gs_mip4[1][0], gs_mip4[1][1]);
  }
}
