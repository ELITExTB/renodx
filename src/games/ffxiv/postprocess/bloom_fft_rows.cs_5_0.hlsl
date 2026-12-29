// Bloom, Convolution: forward FFT of one row (bloom_fft.hlsli). CUSTOM_PASS_2: 0 = the image (t20 =
// the bright pass, resampled into the window with 4 taps against aliasing of thin neon, weighted
// like Glare's streak source), 1 = the kernel (t20 = bloom_fft_kernel's output). u0 = R, G, u1 = B.
// Only the image is divided by N: the kernel's spectrum is divided by its own frequency 0 value
// later, and with 1 / N that value fell below the 1e-6 guard above 4K (Melchior, review 7).
#define FFT_N BLOOM_FFT_WIDTH
#define FFT_LOG2 10u
#include "../shared.h"
#include "./bloom_fft.hlsli"

RWTexture2D<float2> u_output_b : register(u1);

[numthreads(FFT_N / 2u, 1, 1)]
void main(uint3 group : SV_GroupID, uint3 thread : SV_GroupThreadID) {
  const uint row = group.y;
  const float2 active = float2(BLOOM_FFT_ACTIVE_WIDTH, BLOOM_FFT_ACTIVE_HEIGHT);
  [unroll] for (uint part = 0u; part < 2u; ++part) {
    const uint x = thread.x + part * (FFT_N / 2u);
    float3 value = 0.f;
    if (CUSTOM_PASS_2 > 0.5f) {
      value = t_source.Load(int3(x, row, 0)).rgb;
    } else if (x >= BLOOM_FFT_PAD_X && x < BLOOM_FFT_PAD_X + BLOOM_FFT_ACTIVE_WIDTH
               && row >= BLOOM_FFT_PAD_Y && row < BLOOM_FFT_PAD_Y + BLOOM_FFT_ACTIVE_HEIGHT) {
      const float2 uv = (float2(x - BLOOM_FFT_PAD_X, row - BLOOM_FFT_PAD_Y) + 0.5f) / active;
      const float2 offset = 0.25f / active;
      [unroll] for (uint tap = 0u; tap < 4u; ++tap) {
        const float2 side = float2((tap & 1u) != 0u ? 1.f : -1.f, (tap & 2u) != 0u ? 1.f : -1.f);
        value += StarSource(max(t_source.SampleLevel(s_linear_clamp, uv + side * offset, 0).rgb, 0.f));
      }
      value *= 0.25f;
    }
    if (CUSTOM_PASS_2 < 0.5f) {
      value *= 1.f / float(FFT_N);
    }
    s_rg[x] = float4(value.r, 0.f, value.g, 0.f);
    s_b[x] = float2(value.b, 0.f);
  }
  GroupMemoryBarrierWithGroupSync();
  FftForward(thread.x);
  [unroll] for (uint part = 0u; part < 2u; ++part) {
    const uint x = thread.x + part * (FFT_N / 2u);
    u_output[int2(x, row)] = s_rg[x];
    u_output_b[int2(x, row)] = s_b[x];
  }
}
