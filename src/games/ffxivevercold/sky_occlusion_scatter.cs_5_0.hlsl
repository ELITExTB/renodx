// Sky occlusion: writes the sun cascades' depth into the top down height maps.
// Every cascade texel is the first surface the sun hits, a real point in the world; reprojected
// into the height maps it keeps the highest one per texel (InterlockedMax). The roofs, tree tops
// and wall tops that cover the sky are all seen by the sun. Texels at the cleared depth (nothing
// drawn) and at the near plane (casters flattened onto it by the game's max(z, 1e-5)) are skipped.
//
// The near cascades are much finer than the near map: blocks of texels about one near map texel
// wide write only their highest point, instead of every texel contending for the same map texel.
// Each thread group is one 8x8 tile of the atlas: every thread loads one texel (only its height
// first), the group reduces each block to its highest texel in group shared memory (ties: the
// first in row order, as a serial loop would), and one thread per block writes it.
// The far map is only read where the near map doesn't reach (sky_occlusion_search.hlsli), so
// casters deep inside the near map are written to the near map only: a far map texel read just
// outside it covers at most 32 far texels (its coarsest mip), the rest is never read.
// Tiles whose casters can't land in the far map at all (the wide far cascades) load nothing.
#include "./sky_occlusion_common.hlsli"

Texture2D<float> g_CascadeAtlasT : register(t20);  // cascades stacked vertically, square
Buffer<float4> g_SkyData : register(t21);
RWTexture2D<uint> u_near_map : register(u0);       // mip 0
RWTexture2D<uint> u_far_map : register(u1);        // mip 0

static const uint MAX_BLOCK = 8u;
static const float FAR_READ_MARGIN_TEXELS = 34.f;  // the coarsest mip (32 texels) and rounding

groupshared float gs_height[64];
groupshared uint gs_index[64];

// Cascade texel -> clip xy. The game's cascade viewports start half a texel in (FFXIV's half pixel
// offset), so texel x is at clip x = 2 * x / size - 1.
float2 CascadeClip(uint2 texel, float size) {
  const float2 cascade_uv = float2(texel) / size;
  return float2(cascade_uv.x * 2.f - 1.f, 1.f - cascade_uv.y * 2.f);
}

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID, uint3 group_thread : SV_GroupThreadID, uint group_index : SV_GroupIndex) {
  uint2 size;
  g_CascadeAtlasT.GetDimensions(size.x, size.y);
  // Whole groups are in or out (the atlas is a multiple of 8 on both axes); no early return, every
  // thread reaches the group syncs.
  const uint cascade = min(vThreadID.y / size.x, SKY_MAX_CASCADES - 1u);
  bool active = all(vThreadID.xy < size) && vThreadID.y / size.x < SKY_MAX_CASCADES;
  const float4x4 cascade_to_sky = LoadSkyMatrix(g_SkyData, SKY_DATA_CASCADES + cascade * 4u);
  active = active && cascade_to_sky[3].w == 1.f;  // all zero: no camera captured for this cascade

  // Block size: near map texel / cascade texel (a clip unit is half the cascade's width).
  const float4 near_map = g_SkyData[SKY_DATA_NEAR_MAP];
  const float4 far_map = g_SkyData[SKY_DATA_FAR_MAP];
  const float cascade_texel = length(float2(cascade_to_sky[0].x, cascade_to_sky[1].x)) * 2.f / size.x;
  const float near_texel = 2.f * near_map.z / SKY_HEIGHT_MAP_SIZE;
  const uint block = (uint)clamp(exp2(floor(log2(max(near_texel / cascade_texel, 1.f)))), 1.f, float(MAX_BLOCK));
  const uint2 local = uint2(vThreadID.x, vThreadID.y - cascade * size.x);

  // The tile's casters land between its corners at depth 0 and 1 (orthographic: affine): outside
  // the far map (which contains the near map), nothing to load.
  if (active) {
    const uint2 tile = local & ~7u;
    float2 low = 1e30f;
    float2 high = -1e30f;
    [unroll]
    for (uint corner = 0u; corner < 8u; ++corner) {
      const uint2 texel = tile + uint2(corner & 1u, (corner >> 1u) & 1u) * 8u;
      const float2 xy = mul(cascade_to_sky, float4(CascadeClip(texel, float(size.x)), float(corner >> 2u), 1.f)).xy;
      low = min(low, xy);
      high = max(high, xy);
    }
    active = all(high >= far_map.xy - far_map.z) && all(low <= far_map.xy + far_map.z);
  }

  // This thread's texel: its height above the bottom of the range, -1 for none.
  float height = -1.f;
  if (active) {
    const float depth = g_CascadeAtlasT.Load(int3(local.x, local.y + cascade * size.x, 0));
    if (depth > 1e-4f && depth < 0.99999f) {
      const float sky_z = dot(cascade_to_sky[2], float4(CascadeClip(local, float(size.x)), depth, 1.f));
      if (sky_z < 1.f) height = 1.f - sky_z;  // above the bottom of the range
    }
  }

  // The highest texel of each block (block 1: every texel itself).
  gs_height[group_index] = height;
  gs_index[group_index] = group_index;
  [unroll]
  for (uint span = 1u; span < MAX_BLOCK; span *= 2u) {
    GroupMemoryBarrierWithGroupSync();
    const bool leader = span < block && all((group_thread.xy & (2u * span - 1u)) == 0u);
    float best = gs_height[group_index];
    uint best_index = gs_index[group_index];
    if (leader) {
      // The other three quarters, in row order (right, below, below right): a strictly higher one,
      // or an equal one earlier in row order, wins.
      [unroll]
      for (uint i = 1u; i < 4u; ++i) {
        const uint other = group_index + (i & 1u) * span + (i >> 1u) * span * 8u;
        const float other_height = gs_height[other];
        const uint other_index = gs_index[other];
        if (other_height > best || (other_height == best && other_index < best_index)) {
          best = other_height;
          best_index = other_index;
        }
      }
    }
    GroupMemoryBarrierWithGroupSync();
    if (leader) {
      gs_height[group_index] = best;
      gs_index[group_index] = best_index;
    }
  }
  GroupMemoryBarrierWithGroupSync();

  // One write per block, from its top left thread.
  if (!active || any((group_thread.xy & (block - 1u)) != 0u)) return;
  const float best_height = gs_height[group_index];
  if (best_height < 0.f) return;
  const uint winner = gs_index[group_index];
  const uint2 texel = (local & ~7u) + uint2(winner & 7u, winner >> 3u);
  const float winner_depth = g_CascadeAtlasT.Load(int3(texel.x, texel.y + cascade * size.x, 0));
  const float2 best_xy = mul(cascade_to_sky, float4(CascadeClip(texel, float(size.x)), winner_depth, 1.f)).xy;

  const uint encoded = EncodeSkyHeight(best_height);
  uint ignored;
  const float2 near_uv = SkyMapUv(best_xy, near_map);
  if (InsideSkyMap(near_uv)) InterlockedMax(u_near_map[uint2(near_uv * SKY_HEIGHT_MAP_SIZE)], encoded, ignored);
  // Far map: not where only the near map is read (and not at all when both cover the same area).
  const float far_texel = 2.f * far_map.z / SKY_HEIGHT_MAP_SIZE;
  const float2 from_near = abs(best_xy - near_map.xy);
  if (far_map.z > near_map.z && max(from_near.x, from_near.y) >= near_map.z - FAR_READ_MARGIN_TEXELS * far_texel) {
    const float2 far_uv = SkyMapUv(best_xy, far_map);
    if (InsideSkyMap(far_uv)) InterlockedMax(u_far_map[uint2(far_uv * SKY_HEIGHT_MAP_SIZE)], encoded, ignored);
  }
}
