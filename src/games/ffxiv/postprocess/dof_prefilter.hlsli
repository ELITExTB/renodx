// First pass of the bokeh: half res color (linear) and coc, and the background alone.
#include "./dof_coc.hlsli"

Texture2D<float4> t_color : register(t20);  // the composite's input
RWTexture2D<float4> u_output : register(u0);
RWTexture2D<float4> u_background : register(u1);

[numthreads(8, 8, 1)]
void main(uint2 pixel : SV_DispatchThreadID) {
  const uint2 last = DOF_SIZE - 1u;
  float4 samples[4];
  [unroll]
  for (uint i = 0u; i < 4u; ++i) {
    samples[i] = t_color.Load(uint3(min(pixel * 2u + uint2(i & 1u, i >> 1u), last), 0u));
    samples[i].rgb = DofDecode(samples[i].rgb);
    samples[i].a = DofCoc(samples[i].a);
  }
  u_output[pixel] = DofMerge(samples);
  u_background[pixel] = DofMergeBackground(samples);
}
