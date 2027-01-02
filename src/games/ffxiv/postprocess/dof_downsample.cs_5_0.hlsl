// Next mip of the bokeh's half res color and coc: the gather reads the level its samples are apart.
#include "./dof_common.hlsli"

Texture2D<float4> t_source : register(t20);
RWTexture2D<float4> u_output : register(u0);

[numthreads(8, 8, 1)]
void main(uint2 pixel : SV_DispatchThreadID) {
  uint2 size;
  t_source.GetDimensions(size.x, size.y);
  float4 samples[4];
  [unroll]
  for (uint i = 0u; i < 4u; ++i) {
    samples[i] = t_source.Load(uint3(min(pixel * 2u + uint2(i & 1u, i >> 1u), size - 1u), 0u));
  }
  u_output[pixel] = DofMerge(samples);
}
