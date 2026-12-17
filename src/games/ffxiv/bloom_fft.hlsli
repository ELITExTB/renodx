// Bloom, Convolution: a star (six rays and a faint colored ring) convolved with the bright pass's
// brightest sources by FFT (concept by Melchior, Dec 2026; own implementation). The bright pass is
// resampled into the middle of a zero bordered 1024 x 512 grid (shared.h), transformed (rows, then
// columns), multiplied by the transformed kernel, transformed back; the glow itself stays the Glare
// pyramid's. Real channels as complex numbers: R and G in one float4 (re, im, re, im), B in a float2.
// Forward is decimation in frequency (natural order in, bit reversed out), inverse decimation in
// time (bit reversed in, natural out): image and kernel spectra share the bit reversed order, so
// neither direction needs a reordering. Forward divides by N, inverse doesn't.
// Each thread does one butterfly per stage on its own pair of indices, so one barrier per stage
// is enough; the caller syncs after filling s_rg / s_b. FFT_N and FFT_LOG2 come from the shader.
#include "./bloom_common.hlsli"

groupshared float4 s_rg[FFT_N];
groupshared float2 s_b[FFT_N];

float2 ComplexMul(float2 a, float2 b) {
  return float2(a.x * b.x - a.y * b.y, a.x * b.y + a.y * b.x);
}

// One butterfly of stage `stage` (half length 2^stage) for thread `tid`: the pair (i0, i1).
uint2 FftPair(uint tid, uint stage) {
  const uint half_length = 1u << stage;
  const uint i0 = ((tid >> stage) << (stage + 1u)) + (tid & (half_length - 1u));
  return uint2(i0, i0 + half_length);
}

float2 FftTwiddle(uint tid, uint stage, float direction) {
  const uint half_length = 1u << stage;
  float s, c;
  sincos(direction * 3.14159265f * float(tid & (half_length - 1u)) / float(half_length), s, c);
  return float2(c, s);
}

void FftForward(uint tid) {
  [unroll] for (uint done = 0u; done < FFT_LOG2; ++done) {
    const uint stage = FFT_LOG2 - 1u - done;
    const uint2 pair = FftPair(tid, stage);
    const float2 w = FftTwiddle(tid, stage, -1.f);
    const float4 u_rg = s_rg[pair.x];
    const float4 d_rg = u_rg - s_rg[pair.y];
    s_rg[pair.x] = u_rg + s_rg[pair.y];
    s_rg[pair.y] = float4(ComplexMul(d_rg.xy, w), ComplexMul(d_rg.zw, w));
    const float2 u_b = s_b[pair.x];
    const float2 v_b = s_b[pair.y];
    s_b[pair.x] = u_b + v_b;
    s_b[pair.y] = ComplexMul(u_b - v_b, w);
    GroupMemoryBarrierWithGroupSync();
  }
}

void FftInverse(uint tid) {
  [unroll] for (uint stage = 0u; stage < FFT_LOG2; ++stage) {
    const uint2 pair = FftPair(tid, stage);
    const float2 w = FftTwiddle(tid, stage, 1.f);
    const float4 u_rg = s_rg[pair.x];
    const float4 v_rg = s_rg[pair.y];
    const float4 vw_rg = float4(ComplexMul(v_rg.xy, w), ComplexMul(v_rg.zw, w));
    s_rg[pair.x] = u_rg + vw_rg;
    s_rg[pair.y] = u_rg - vw_rg;
    const float2 u_b = s_b[pair.x];
    const float2 vw_b = ComplexMul(s_b[pair.y], w);
    s_b[pair.x] = u_b + vw_b;
    s_b[pair.y] = u_b - vw_b;
    GroupMemoryBarrierWithGroupSync();
  }
}
