// Sky occlusion: writes the sun cascades' depth into the top down height maps.
// Every cascade texel is the first surface the sun hits, a real point in the world; reprojected
// into the height maps it keeps the highest one per texel (InterlockedMax). The roofs, tree tops
// and wall tops that cover the sky are all seen by the sun. Texels at the cleared depth (nothing
// drawn) and at the near plane (casters flattened onto it by the game's max(z, 1e-5)) are skipped.
//
// The near cascades are much finer than the near map: blocks of texels about one near map texel
// wide write only their highest point, instead of every texel contending for the same map texel.
// Each thread loads a 2x2 quad of texels with one gather; each thread group is one 16x16 tile of
// the atlas. A block of 2 is the thread's own quad; blocks of 4 and 8 are reduced over 2x2 and 4x4
// threads in group shared memory. Ties go to the first texel in row order, as a serial loop would.
// One thread per block writes its winner; with blocks of 1 every texel writes itself.
// The far map is only read where the near map doesn't reach (sky_occlusion_search.hlsli), so
// casters deep inside the near map are written to the near map only: a far map texel read just
// outside it covers at most 32 far texels (its coarsest mip), the rest is never read.
// Tiles whose casters can't land in the far map at all (the wide far cascades) load nothing.
// Those, and blocks of 1 and 2, return before the reduction's group syncs. The path is the same for
// the whole group, but fxc can't tell from buffer loads: it goes through group shared memory (one
// thread writes it, a sync, all read it, a sync), which fxc accepts as uniform.
#include "./sky_occlusion_common.hlsli"

Texture2D<float> g_CascadeAtlasT : register(t20);  // cascades stacked vertically, square
Buffer<float4> g_SkyData : register(t21);
SamplerState s_gather : register(s15);             // gather only: the filter doesn't matter
RWTexture2D<uint> u_near_map : register(u0);       // mip 0
RWTexture2D<uint> u_far_map : register(u1);        // mip 0

static const uint MAX_BLOCK = 8u;
static const uint TILE = 16u;
static const float FAR_READ_MARGIN_TEXELS = 34.f;  // the coarsest mip (32 texels) and rounding

groupshared float gs_height[64];
groupshared uint gs_index[64];
groupshared uint gs_path;  // 0: nothing to write, else the block size  // texel in the tile: y * TILE + x

// Cascade texel -> clip xy. The game's cascade viewports start half a texel in (FFXIV's half pixel
// offset), so texel x is at clip x = 2 * x / size - 1.
float2 CascadeClip(uint2 texel, float size) {
  const float2 cascade_uv = float2(texel) / size;
  return float2(cascade_uv.x * 2.f - 1.f, 1.f - cascade_uv.y * 2.f);
}

void WriteCaster(float4x4 cascade_to_sky, float2 clip, float depth, float height, float4 near_map, float4 far_map) {
  const float2 xy = mul(cascade_to_sky, float4(clip, depth, 1.f)).xy;
  const uint encoded = EncodeSkyHeight(height);
  uint ignored;
  const float2 near_uv = SkyMapUv(xy, near_map);
  if (InsideSkyMap(near_uv)) InterlockedMax(u_near_map[uint2(near_uv * SKY_HEIGHT_MAP_SIZE)], encoded, ignored);
  // Far map: not where only the near map is read (and not at all when both cover the same area).
  const float far_texel = 2.f * far_map.z / SKY_HEIGHT_MAP_SIZE;
  const float2 from_near = abs(xy - near_map.xy);
  if (far_map.z > near_map.z && max(from_near.x, from_near.y) >= near_map.z - FAR_READ_MARGIN_TEXELS * far_texel) {
    const float2 far_uv = SkyMapUv(xy, far_map);
    if (InsideSkyMap(far_uv)) InterlockedMax(u_far_map[uint2(far_uv * SKY_HEIGHT_MAP_SIZE)], encoded, ignored);
  }
}

// The quad's depths and heights above the bottom of the range (-1: none), in row order. Gather
// between the four texel centers; its components are bottom left, bottom right, top right, top left.
void LoadQuad(uint2 quad, uint2 size, uint2 local, float4x4 cascade_to_sky, out float4 depths, out float4 heights) {
  depths = g_CascadeAtlasT.GatherRed(s_gather, (float2(quad) + 1.f) / float2(size)).wzxy;
  heights = -1.f;
  const float2 clip = CascadeClip(local, float(size.x));
  const float2 clip_step = float2(2.f, -2.f) / float(size.x);
  [unroll]
  for (uint i = 0u; i < 4u; ++i) {
    const float sky_z = dot(cascade_to_sky[2], float4(clip + float2(i & 1u, i >> 1u) * clip_step, depths[i], 1.f));
    if (depths[i] > 1e-4f && depths[i] < 0.99999f && sky_z < 1.f) heights[i] = 1.f - sky_z;
  }
}

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID, uint3 group_id : SV_GroupID, uint3 group_thread : SV_GroupThreadID,
          uint group_index : SV_GroupIndex) {
  uint2 size;
  g_CascadeAtlasT.GetDimensions(size.x, size.y);
  // Everything that decides the path is the group's (its 16x16 texel tile; the cascades are a
  // multiple of 16 texels wide, sky_occlusion.hpp): culled tiles and blocks of 1 or 2 return before
  // the reduction's group syncs, which only blocks of 4 and 8 need.
  const uint2 tile_origin = group_id.xy * TILE;
  const uint cascade = min(tile_origin.y / size.x, SKY_MAX_CASCADES - 1u);
  const float4x4 cascade_to_sky = LoadSkyMatrix(g_SkyData, SKY_DATA_CASCADES + cascade * 4u);

  // Block size: near map texel / cascade texel (a clip unit is half the cascade's width).
  const float4 near_map = g_SkyData[SKY_DATA_NEAR_MAP];
  const float4 far_map = g_SkyData[SKY_DATA_FAR_MAP];
  const float cascade_texel = length(float2(cascade_to_sky[0].x, cascade_to_sky[1].x)) * 2.f / size.x;
  const float near_texel = 2.f * near_map.z / SKY_HEIGHT_MAP_SIZE;
  const uint block = (uint)clamp(exp2(floor(log2(max(near_texel / cascade_texel, 1.f)))), 1.f, float(MAX_BLOCK));
  const uint2 tile = uint2(tile_origin.x, tile_origin.y - cascade * size.x);

  // Outside the atlas, or no camera captured for this cascade (all zero): nothing. Else the tile's
  // casters land between its corners at depth 0 and 1 (orthographic: affine): outside the far map
  // (which contains the near map), nothing to load. Decided by the first thread for the group.
  if (group_index == 0u) {
    bool active = all(tile_origin < size) && tile_origin.y / size.x < SKY_MAX_CASCADES && cascade_to_sky[3].w == 1.f;
    if (active) {
      float2 low = 1e30f;
      float2 high = -1e30f;
      [unroll]
      for (uint corner = 0u; corner < 8u; ++corner) {
        const uint2 texel = tile + uint2(corner & 1u, (corner >> 1u) & 1u) * TILE;
        const float2 xy = mul(cascade_to_sky, float4(CascadeClip(texel, float(size.x)), float(corner >> 2u), 1.f)).xy;
        low = min(low, xy);
        high = max(high, xy);
      }
      active = all(high >= far_map.xy - far_map.z) && all(low <= far_map.xy + far_map.z);
    }
    gs_path = active ? block : 0u;
  }
  GroupMemoryBarrierWithGroupSync();
  const uint path = gs_path;
  GroupMemoryBarrierWithGroupSync();
  if (path == 0u) return;

  // Top left texel of this thread's quad.
  const uint2 quad = vThreadID.xy * 2u;
  const uint2 local = uint2(quad.x, quad.y - cascade * size.x);
  float4 depths;
  float4 heights;
  LoadQuad(quad, size, local, cascade_to_sky, depths, heights);
  const float2 clip_step = float2(2.f, -2.f) / float(size.x);

  // The quad's highest texel (a strictly higher one wins, so ties keep the first).
  uint best_quad = 0u;
  [unroll]
  for (uint i = 1u; i < 4u; ++i) {
    if (heights[i] > heights[best_quad]) best_quad = i;
  }

  if (path == 1u) {
    // Every texel itself.
    const float2 clip = CascadeClip(local, float(size.x));
    [unroll]
    for (uint i = 0u; i < 4u; ++i) {
      if (heights[i] >= 0.f) {
        WriteCaster(cascade_to_sky, clip + float2(i & 1u, i >> 1u) * clip_step, depths[i], heights[i], near_map, far_map);
      }
    }
    return;
  }
  if (path == 2u) {
    // The quad is the block: its highest texel, depth already loaded.
    if (heights[best_quad] < 0.f) return;
    const uint2 texel = local + uint2(best_quad & 1u, best_quad >> 1u);
    WriteCaster(cascade_to_sky, CascadeClip(texel, float(size.x)), depths[best_quad], heights[best_quad], near_map, far_map);
    return;
  }

  // Blocks of 4 and 8: the highest texel over 2x2 and 4x4 threads.
  const uint2 tile_texel = (local & (TILE - 1u)) + uint2(best_quad & 1u, best_quad >> 1u);
  gs_height[group_index] = heights[best_quad];
  gs_index[group_index] = tile_texel.y * TILE + tile_texel.x;
  [unroll]
  for (uint span = 1u; span < MAX_BLOCK / 2u; span *= 2u) {
    GroupMemoryBarrierWithGroupSync();
    const bool leader = 2u * span < path && all((group_thread.xy & (2u * span - 1u)) == 0u);
    float best = gs_height[group_index];
    uint best_index = gs_index[group_index];
    if (leader) {
      // The other three quarters (right, below, below right): a strictly higher one, or an equal
      // one earlier in row order, wins.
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
  if (any((group_thread.xy & (path / 2u - 1u)) != 0u)) return;
  const float best_height = gs_height[group_index];
  if (best_height < 0.f) return;
  const uint winner = gs_index[group_index];
  const uint2 texel = tile + uint2(winner % TILE, winner / TILE);
  const float winner_depth = g_CascadeAtlasT.Load(int3(texel.x, texel.y + cascade * size.x, 0));
  WriteCaster(cascade_to_sky, CascadeClip(texel, float(size.x)), winner_depth, best_height, near_map, far_map);
}
