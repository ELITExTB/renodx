#ifndef SRC_GAMES_FFXIV_RAIN_RIPPLES_HLSLI_
#define SRC_GAMES_FFXIV_RAIN_RIPPLES_HLSLI_

// Rings of rain drops on puddles (puddles_mask) and water (water_reflection_trace).
#include "../shared.h"
#include "./puddles_noise.hlsli"

static const float RIPPLE_SLOPE = 0.4f;         // of the highest rings
static const float RIPPLE_WAVE_LENGTH = 0.06f;  // meters, gone where a pixel is half as large

// Slope of the water around the rings of rain drops, height per meter along world x and z. Each layer drops
// one into every cell and period, at a random place where its ring stays inside the cell.
float2 RainRipples(float2 position, float pixel_size) {
  static const uint LAYERS = 6u;
  static const float CELL = 1.1f;     // meters
  static const float PERIOD = 0.8f;   // seconds, a whole number of them in CUSTOM_PUDDLE_TIME's 64
  static const uint CYCLES = 80u;
  static const float SPEED = 0.35f;   // meters per second
  static const float WIDTH = 0.045f;  // of the ring
  static const float MARGIN = (SPEED * PERIOD + 2.f * WIDTH) / CELL;

  float2 slope = 0.f;
  [unroll]
  for (uint layer = 0u; layer < LAYERS; ++layer) {
    const float2 p = position / CELL + layer * float2(0.7549f, 0.5698f);
    const int2 cell = int2(floor(p));
    const uint2 seed = uint2(cell) + layer * uint2(7919u, 104729u);
    const float time = CUSTOM_PUDDLE_TIME / PERIOD + float(Hash(seed).x & 0xFFFFu) / 65536.f;
    const uint2 random = Hash(seed + (uint(time) % CYCLES + 1u) * uint2(3571u, 6101u));
    const float2 center = lerp(MARGIN, 1.f - MARGIN, float2(random & 0xFFFFu) / 65535.f);
    const float2 offset = (p - cell - center) * CELL;
    const float distance = length(offset);
    const float age = frac(time);
    const float wave = distance - age * PERIOD * SPEED;
    // A third of the drops is left out: no regular beat.
    const float strength = (random.x >> 16u) % 3u != 0u ? (1.f - age) * (1.f - age) * saturate(age * 10.f) : 0.f;
    slope += offset / max(distance, 1e-4f)
             * (strength * exp(-wave * wave / (WIDTH * WIDTH)) * sin(wave * (6.2831853f / RIPPLE_WAVE_LENGTH)));
  }
  return slope * (RIPPLE_SLOPE * saturate(2.f - 4.f * pixel_size / RIPPLE_WAVE_LENGTH));
}

#endif  // SRC_GAMES_FFXIV_RAIN_RIPPLES_HLSLI_
