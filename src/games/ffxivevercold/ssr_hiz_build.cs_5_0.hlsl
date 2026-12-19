// Screen space reflections, Hi-Z level 1 from the game's view positions (see ssr_common.hlsli).
// Also marks the 8x8 tiles that can hold a reflection (a surface smoother than the max roughness;
// every tile in a debug view): the later passes skip the others (ssr.hpp). A superset of the
// pixels SsrLoadSurface accepts, so no reflection is lost. A group covers 16x16 pixels, 2x2 tiles:
// the marks are gathered in group shared memory and each tile is stored once (one store per pixel
// to the few texels of the tile texture was half the pass). The last row or column of an odd sized
// screen reaches one pixel into the next group's tiles: those store directly.
#include "./ssr_common.hlsli"

Texture2D<float4> view_position : register(t0);
Texture2D<float4> gbuffer1 : register(t1);  // the game's G-buffer 1 (roughness)
RWTexture2D<float2> hiz : register(u0);
RWTexture2D<uint> tiles : register(u1);     // 8x8 pixels per texel, cleared to 0 before

groupshared uint gs_marked[4];  // the group's 2x2 tiles

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID, uint3 group_id : SV_GroupID, uint group_index : SV_GroupIndex) {
  if (group_index < 4u) gs_marked[group_index] = 0u;
  GroupMemoryBarrierWithGroupSync();

  uint2 size;
  hiz.GetDimensions(size.x, size.y);
  const uint2 group_tile = group_id.xy * 2u;
  // No early return before the second group sync.
  if (all(id.xy < size)) {
    uint2 source_size;
    view_position.GetDimensions(source_size.x, source_size.y);
    const uint2 first = id.xy * 2u;
    const uint2 last = SsrHizLast(id.xy, size, source_size);
    float2 bounds = SSR_HIZ_EMPTY;
    [unroll] for (uint y = 0u; y < 3u; ++y) {
      [unroll] for (uint x = 0u; x < 3u; ++x) {
        const uint2 p = first + uint2(x, y);
        if (!all(p <= last)) continue;
        // Both loads up front (the material behind the surface test made them wait on each other).
        const float3 position = view_position.Load(int3(p, 0)).xyz;
        const float4 material = gbuffer1.Load(int3(p, 0));
        bounds = SsrHizMerge(bounds, SsrHizTexel(position));
        if (CUSTOM_SSR_DEBUG >= 1.5f || (GiIsSurface(position) && SsrRoughness(material) < CUSTOM_SSR_MAX_ROUGHNESS)) {
          const uint2 tile = (p >> 3u) - group_tile;
          if (all(tile < 2u)) {
            gs_marked[tile.y * 2u + tile.x] = 1u;
          } else {
            tiles[p >> 3u] = 1u;
          }
        }
      }
    }
    hiz[id.xy] = bounds;
  }
  GroupMemoryBarrierWithGroupSync();
  if (group_index < 4u && gs_marked[group_index] != 0u) {
    tiles[group_tile + uint2(group_index & 1u, group_index >> 1u)] = 1u;
  }
}
