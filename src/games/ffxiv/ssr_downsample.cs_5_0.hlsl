// Screen space reflections, pyramid mip n from mip n - 1: mean of the 2x2 premultiplied texels
// (color * confidence, confidence), so a mip holds the mean reflection of its hits and their
// coverage. The composite reads the level of the surface's blur (ssr_trace).
Texture2D<float4> source : register(t0);
RWTexture2D<float4> destination : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
  uint2 size, source_size;
  destination.GetDimensions(size.x, size.y);
  source.GetDimensions(source_size.x, source_size.y);
  if (any(id.xy >= size)) return;
  const int2 last = int2(source_size) - 1;
  const int2 p = int2(id.xy) * 2;
  destination[id.xy] = 0.25f * (source.Load(int3(min(p, last), 0)) + source.Load(int3(min(p + int2(1, 0), last), 0))
                                + source.Load(int3(min(p + int2(0, 1), last), 0)) + source.Load(int3(min(p + int2(1, 1), last), 0)));
}
