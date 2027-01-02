// First pass of the bokeh: half res color (linear) and coc.
#include "./dof_coc.hlsli"

Texture2D<float4> t_color : register(t20);  // the composite's input
RWTexture2D<float4> u_output : register(u0);

static const float MAX_COLOR = 32768.f;  // half floats, infinity would spread

[numthreads(8, 8, 1)]
void main(uint2 pixel : SV_DispatchThreadID) {
  const uint2 last = DOF_SIZE - 1u;
  float4 samples[4];
  [unroll]
  for (uint i = 0u; i < 4u; ++i) {
    samples[i] = t_color.Load(uint3(min(pixel * 2u + uint2(i & 1u, i >> 1u), last), 0u));
    samples[i].rgb = min(max(samples[i].rgb, 0.f), MAX_COLOR);
    samples[i].a = DofCoc(samples[i].a);
  }
  u_output[pixel] = DofMerge(samples);
}
