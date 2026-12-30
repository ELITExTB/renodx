#ifndef SRC_GAMES_FFXIV_PUDDLES_NOISE_HLSLI_
#define SRC_GAMES_FFXIV_PUDDLES_NOISE_HLSLI_

// Noise fixed in the world, for puddles and snow.

static const float GROUND_NOISE_SCALE = 6.5f;  // makes a level its share of the area (measured)

uint2 Hash(uint2 v) {
  v = v * 1664525u + 1013904223u;
  v.x += v.y * 1664525u;
  v.y += v.x * 1664525u;
  v ^= v >> 16u;
  v.x += v.y * 1664525u;
  v.y += v.x * 1664525u;
  return v ^ (v >> 16u);
}

float2 NoiseGradient(int2 cell) {
  float2 gradient;
  sincos(float(Hash(uint2(cell)).x & 0xFFFFu) * (6.2831853f / 65536.f), gradient.y, gradient.x);
  return gradient;
}

float GradientNoise(float2 position) {
  const float2 cell = floor(position);
  const float2 f = position - cell;
  const float2 blend = f * f * f * (f * (f * 6.f - 15.f) + 10.f);
  const int2 base = int2(cell);
  const float a = dot(NoiseGradient(base), f);
  const float b = dot(NoiseGradient(base + int2(1, 0)), f - float2(1.f, 0.f));
  const float c = dot(NoiseGradient(base + int2(0, 1)), f - float2(0.f, 1.f));
  const float d = dot(NoiseGradient(base + int2(1, 1)), f - float2(1.f, 1.f));
  return lerp(lerp(a, b, blend.x), lerp(c, d, blend.x), blend.y);
}

// Height of the ground for water and snow, evenly distributed over 0..1 (so a level is a share of the area).
// footprint: size of the pixel on the ground, in noise units (fades the finer octaves out).
float GroundHeight(float2 position, float footprint) {
  static const float2x2 ROTATION = float2x2(0.8f, -0.6f, 0.6f, 0.8f);
  float height = GradientNoise(position);
  float weight = 0.5f;
  float frequency = 2.13f;
  [unroll]
  for (uint octave = 0u; octave < 2u; ++octave) {
    position = mul(ROTATION, position) + 17.3f;
    height += GradientNoise(position * frequency) * weight * saturate(2.f - 4.f * footprint * frequency);
    weight *= 0.5f;
    frequency *= 2.13f;
  }
  return 1.f / (1.f + exp(-GROUND_NOISE_SCALE * height));
}

#endif  // SRC_GAMES_FFXIV_PUDDLES_NOISE_HLSLI_
