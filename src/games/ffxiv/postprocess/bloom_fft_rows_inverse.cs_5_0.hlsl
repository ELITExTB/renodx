// Bloom, Convolution: inverse FFT of one row (bloom_fft.hlsli), t20 / t21 = the columns' R, G / B.
// u0 = the convolved stars (real part, ringing below 0 dropped), the whole grid.
#define FFT_N BLOOM_FFT_WIDTH
#define FFT_LOG2 10u
#include "../shared.h"
#include "./bloom_fft.hlsli"

[numthreads(FFT_N / 2u, 1, 1)]
void main(uint3 group : SV_GroupID, uint3 thread : SV_GroupThreadID) {
  const uint row = group.y;
  [unroll] for (uint part = 0u; part < 2u; ++part) {
    const uint x = thread.x + part * (FFT_N / 2u);
    s_rg[x] = t_source.Load(int3(x, row, 0));
    s_b[x] = t_detail.Load(int3(x, row, 0)).xy;
  }
  GroupMemoryBarrierWithGroupSync();
  FftInverse(thread.x);
  [unroll] for (uint part = 0u; part < 2u; ++part) {
    const uint x = thread.x + part * (FFT_N / 2u);
    u_output[int2(x, row)] = float4(max(float3(s_rg[x].x, s_rg[x].z, s_b[x].x), 0.f), 0.f);
  }
}
