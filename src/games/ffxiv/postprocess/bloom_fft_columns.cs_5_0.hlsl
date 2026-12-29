// Bloom, Convolution: one column (bloom_fft.hlsli), t20 / t21 = the rows' R, G / B spectra.
// CUSTOM_PASS_2 = 0 (the image): forward, times the kernel's spectrum (t22, divided by its
// value at frequency 0, so every channel's kernel sums to 1 and the star stays neutral), inverse;
// u0 / u1 = R, G / B. 1 (the kernel): forward only, u0 = the real part of R, G, B (the kernel is
// point symmetric, so its spectrum is real).
#define FFT_N BLOOM_FFT_HEIGHT
#define FFT_LOG2 9u
#include "../shared.h"
#include "./bloom_fft.hlsli"

Texture2D<float4> t_kernel : register(t22);
RWTexture2D<float2> u_output_b : register(u1);

[numthreads(FFT_N / 2u, 1, 1)]
void main(uint3 group : SV_GroupID, uint3 thread : SV_GroupThreadID) {
  const uint column = group.x;
  const float scale = (CUSTOM_PASS_2 > 0.5f ? 1.f : 1.f / float(FFT_N));  // only the image (see bloom_fft_rows)
  [unroll] for (uint part = 0u; part < 2u; ++part) {
    const uint y = thread.x + part * (FFT_N / 2u);
    s_rg[y] = t_source.Load(int3(column, y, 0)) * scale;
    s_b[y] = t_detail.Load(int3(column, y, 0)).xy * scale;
  }
  GroupMemoryBarrierWithGroupSync();
  FftForward(thread.x);

  if (CUSTOM_PASS_2 > 0.5f) {
    [unroll] for (uint part = 0u; part < 2u; ++part) {
      const uint y = thread.x + part * (FFT_N / 2u);
      u_output[int2(column, y)] = float4(s_rg[y].x, s_rg[y].z, s_b[y].x, 0.f);
    }
    return;
  }

  const float3 kernel_sum = max(t_kernel.Load(int3(0, 0, 0)).rgb, 1e-6f);
  [unroll] for (uint part = 0u; part < 2u; ++part) {
    const uint y = thread.x + part * (FFT_N / 2u);
    const float3 kernel_value = t_kernel.Load(int3(column, y, 0)).rgb / kernel_sum;
    s_rg[y] *= kernel_value.rrgg;
    s_b[y] *= kernel_value.b;
  }
  GroupMemoryBarrierWithGroupSync();
  FftInverse(thread.x);
  [unroll] for (uint part = 0u; part < 2u; ++part) {
    const uint y = thread.x + part * (FFT_N / 2u);
    u_output[int2(column, y)] = s_rg[y];
    u_output_b[int2(column, y)] = s_b[y];
  }
}
