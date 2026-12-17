// Bloom, Convolution: the star kernel on the FFT grid, centered on texel (0, 0) (negative offsets
// wrap to the far end). Built only when the bright pass size or Glare Length changes (bloom.hpp).
// Distances are in bright pass texels (CUSTOM_PASS_0/1 = bright pass texels per grid texel), so
// the star matches Glare's at every resolution and stays round at any aspect ratio.
// - Rays: Glare's three axes (15, 75, 135 degrees, six rays), falling off like its streaks
//   (attenuation^distance, GlareAttenuation), as antialiased lines (a gaussian across, about one
//   texel wide, slightly widening outwards): thin lines sampled per texel came out dotted.
// - Corona: a faint ring around the source, red outside, blue inside.
// Red reaches slightly further than blue (as in Glare). Each part is divided by its integral so
// the shares hold at every length (Melchior's draft gave the ring 51-75 % of the energy and the
// rays 18-44 %, moving with the length); window losses and the per channel sums are evened out by
// the division by the spectrum's value at frequency 0 (bloom_fft_columns).
// Window: the reach before light wraps into the picture (shared.h), a bit inside.
// Written to an RGBA32F texture: the values (about 1e-6 to 1e-2) are mostly below FP16's normal range.
#include "./bloom_common.hlsli"

static const float kCoronaShare = 0.1f;
static const float kCoronaRadius = 14.f;  // bright pass texels
static const float kCoronaWidth = 4.5f;
static const float kRayWidening = 0.02f;  // texels of width per texel of distance
static const float3 kChannelScale = float3(0.92f, 1.f, 1.09f);  // distances scaled per channel

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
  if (id.x >= BLOOM_FFT_WIDTH || id.y >= BLOOM_FFT_HEIGHT) return;
  const float2 offset = float2(id.x <= BLOOM_FFT_WIDTH / 2u ? float(id.x) : float(id.x) - float(BLOOM_FFT_WIDTH),
                               id.y <= BLOOM_FFT_HEIGHT / 2u ? float(id.y) : float(id.y) - float(BLOOM_FFT_HEIGHT));
  const float2 texel_scale = float2(CUSTOM_PASS_0, CUSTOM_PASS_1);
  const float2 p = offset * texel_scale;
  const float window = (1.f - smoothstep(200.f, 248.f, abs(offset.x))) * (1.f - smoothstep(96.f, 124.f, abs(offset.y)));

  const float decay = -1.f / log(GlareAttenuation());  // 1 / e length of Glare's streaks
  const float ray_width = 0.6f * max(1.f, max(texel_scale.x, texel_scale.y));  // at least ~0.6 grid texels

  float3 rays = 0.f;
  [unroll] for (uint axis = 0u; axis < 3u; ++axis) {
    float s, c;
    sincos((15.f + 60.f * float(axis)) * 3.14159265f / 180.f, s, c);
    const float along = abs(dot(p, float2(c, s)));
    const float across = dot(p, float2(-s, c));
    const float width = ray_width + kRayWidening * along;
    rays += exp(-along * kChannelScale / decay) * exp(-0.5f * across * across / (width * width));
  }
  // Integral of the six rays: 2 per axis * integral of exp(-t s / d) (w0 + k t) * sqrt(2 pi).
  rays /= 6.f * 2.5066283f * (ray_width * decay / kChannelScale + kRayWidening * decay * decay / (kChannelScale * kChannelScale));

  const float3 ring = (length(p) * kChannelScale - kCoronaRadius) / kCoronaWidth;
  // Integral of the ring: 2 pi R w sqrt(2 pi) / s^2.
  const float3 corona = exp(-0.5f * ring * ring) * kChannelScale * kChannelScale
                        / (6.2831853f * kCoronaRadius * kCoronaWidth * 2.5066283f);

  u_output[id.xy] = float4(((1.f - kCoronaShare) * rays + kCoronaShare * corona) * window, 0.f);
}
