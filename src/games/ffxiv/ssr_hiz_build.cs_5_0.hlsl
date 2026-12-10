// Screen space reflections, Hi-Z level 1 from the game's view positions (see ssr_common.hlsli).
#include "./ssr_common.hlsli"

Texture2D<float4> view_position : register(t0);
RWTexture2D<float2> hiz : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
  uint2 size;
  hiz.GetDimensions(size.x, size.y);
  if (any(id.xy >= size)) return;
  uint2 source_size;
  view_position.GetDimensions(source_size.x, source_size.y);
  const uint2 first = id.xy * 2u;
  const uint2 last = SsrHizLast(id.xy, size, source_size);
  float2 bounds = SSR_HIZ_EMPTY;
  [unroll] for (uint y = 0u; y < 3u; ++y) {
    [unroll] for (uint x = 0u; x < 3u; ++x) {
      const uint2 p = first + uint2(x, y);
      if (all(p <= last)) bounds = SsrHizMerge(bounds, SsrHizTexel(view_position.Load(int3(p, 0)).xyz));
    }
  }
  hiz[id.xy] = bounds;
}
