// Next mip of the bokeh's half res color and coc and of the background: the gather reads the level its samples are apart.
#include "./dof_common.hlsli"

Texture2D<float4> t_source : register(t20);
Texture2D<float4> t_background : register(t21);
RWTexture2D<float4> u_output : register(u0);
RWTexture2D<float4> u_background : register(u1);

[numthreads(8, 8, 1)]
void main(uint2 pixel : SV_DispatchThreadID) {
  uint2 size;
  t_source.GetDimensions(size.x, size.y);
  float4 samples[4];
  float4 background[4];
  [unroll]
  for (uint i = 0u; i < 4u; ++i) {
    const uint3 source = uint3(min(pixel * 2u + uint2(i & 1u, i >> 1u), size - 1u), 0u);
    samples[i] = t_source.Load(source);
    background[i] = t_background.Load(source);
    background[i] = float4(background[i].rgb / max(background[i].a, 0.000001f), background[i].a * DOF_FAR_RADIUS);
  }
  u_output[pixel] = DofMerge(samples);
  u_background[pixel] = DofMergeBackground(background);
}
