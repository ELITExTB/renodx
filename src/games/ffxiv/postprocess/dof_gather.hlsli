// The discs at half res, two layers:
// - behind: what is behind the focus, blurred. Where something in front of it is blurred, its surroundings instead, for
//   what shows through its soft edge (premultiplied, alpha 0: nothing).
// - front: what is in front of the focus, blurred over everything (premultiplied, alpha its coverage).
#include "./dof_common.hlsli"
#ifndef DOF_PHOTO
#include "./dof_share.hlsli"
#endif

SamplerState s_linear_clamp : register(s15);
Texture2D<float4> t_color : register(t20);  // dof_prefilter, all mips
Texture2D<float2> t_tiles : register(t21);  // dof_dilate
Texture2D<float4> t_background : register(t23);  // dof_prefilter, all mips: what is behind the focus (DofMergeBackground)
RWTexture2D<float4> u_behind : register(u0);
RWTexture2D<float4> u_front : register(u1);

// The shape of the lens, a circle without these:
// - DOF_OVAL: an anamorphic lens, half as wide as high.
// - DOF_DONUT: a mirror lens, the mirror in front covers the middle.
#if defined(DOF_OVAL) || defined(DOF_DONUT)
static const uint MAX_RINGS = 8u;  // sharper edges, else the shape is hard to see
#else
static const uint MAX_RINGS = 5u;
#endif
#ifdef DOF_OVAL
static const float LENS_WIDTH = 0.5f;
#else
static const float LENS_WIDTH = 1.f;
#endif
#ifdef DOF_DONUT
static const float LENS_HOLE = 0.5f;  // share of the radius
#else
static const float LENS_HOLE = 0.f;
#endif
static const float MAX_LEVEL = 5.f;  // dof.hpp MIPS
static const float LARGE_BIAS = 0.5f;

// Rings of 8, 16, 24 .. samples around the center: all stand for the same area, (pi / 4) * spacing^2. Very large discs
// get more than MAX_RINGS, so that the last mip still covers the gaps (GatherLevel).
uint RingCount(float radius) {
  return clamp((uint)ceil(radius * 0.5f), 1u, max(MAX_RINGS, (uint)ceil(radius / exp2(MAX_LEVEL - LARGE_BIAS))));
}

// The mip whose texels are as wide as the samples are apart. Large discs read a coarser one, a lamp would show the rings.
float GatherLevel(float radius, float spacing) {
  return clamp(log2(spacing) + LARGE_BIAS * saturate(radius / 64.f - 1.f), 0.f, MAX_LEVEL);
}

// The share of a ring's area inside a disc of this radius (both in rings) and outside its hole.
float RingCoverage(uint ring, float radius) {
  float coverage = saturate(radius - ring + 0.5f);
#ifdef DOF_DONUT
  const float inner = max((float)ring - 0.5f, 0.f);
  const float outer = ring + 0.5f;
  const float hole = LENS_HOLE * radius;
  coverage *= saturate((outer * outer - hole * hole) / (outer * outer - inner * inner));
#endif
  return coverage;
}

// Last position (half res pixels) whose samples stay in the picture at this level and the finer one: with dynamic
// resolution old pixels lie behind it.
float2 LastPosition(float level) {
  const float texel = exp2(ceil(level));
  return (max(floor(float2((DOF_SIZE + 1u) / 2u) / texel), 1.f) - 0.5f) * texel;
}

float2 RingOffset(uint ring, uint index, float spacing) {
  float2 direction;
  sincos((index + 0.5f * (ring & 1u)) * (2.f * 3.14159265f / (8.f * ring)), direction.y, direction.x);
  direction.x *= LENS_WIDTH;
  return direction * (ring * spacing);
}

[numthreads(8, 8, 1)]
void main(uint2 pixel : SV_DispatchThreadID) {
  uint2 texture_size;
  t_color.GetDimensions(texture_size.x, texture_size.y);
  const float4 center = t_color.Load(uint3(pixel, 0u));
  const float2 position = pixel + 0.5f;
  const float front_radius = t_tiles.Load(uint3(pixel / DOF_TILE, 0u)).x;

  float4 behind = 0.f;
  float4 front = 0.f;

  const float4 background = t_background.Load(uint3(pixel, 0u));
  const float background_radius = background.a * DOF_FAR_RADIUS;
  [branch]
  if (background_radius > DOF_MIN_COC) {
    const uint rings = RingCount(background_radius);
    const float spacing = background_radius / (rings + 0.5f);
    const float level = GatherLevel(background_radius, spacing);
    const float2 last = LastPosition(level);
    // The center at the samples' level too, else a small light leaves a bright dot in the middle of its disc.
    const float4 middle = t_background.SampleLevel(s_linear_clamp, min(position, last) / texture_size, level);
    behind = (middle.a > 0.5f * background.a ? middle : background);
    behind /= behind.a;
#ifdef DOF_DONUT
    // In the hole: only for where everything around is sharp.
    behind *= 0.0001f;
#endif
    for (uint ring = 1u; ring <= rings; ++ring) {
      for (uint i = 0u; i < 8u * ring; ++i) {
        const float2 uv = min(position + RingOffset(ring, i, spacing), last) / texture_size;
        const float4 color = t_background.SampleLevel(s_linear_clamp, uv, level);
        // What is farther away doesn't blur over what is closer. Smaller discs aren't made brighter for their size:
        // at the edge of something sharp that gave it a halo.
        const float radius = min(color.a * DOF_FAR_RADIUS, background_radius);
        behind += float4(color.rgb / max(color.a, 0.000001f), 1.f) * RingCoverage(ring, radius / spacing);
      }
    }
    behind /= behind.a;
  }

  [branch]
  if (front_radius > DOF_MIN_COC) {
    const uint rings = RingCount(front_radius);
    const float spacing = front_radius / (rings + 0.5f);
    const float level = GatherLevel(front_radius, spacing);
    const float2 last = LastPosition(level);
    float4 surroundings = 0.f;
    for (uint ring = 0u; ring <= rings; ++ring) {
      for (uint i = 0u; i < max(8u * ring, 1u); ++i) {
        const float2 uv = min(position + RingOffset(max(ring, 1u), i, (ring == 0u ? 0.f : spacing)), last) / texture_size;
        const float4 color = t_color.SampleLevel(s_linear_clamp, uv, level);
        const float radius = -color.a;
        // The share of the sample's light that ends up in one sample's area.
        const float extent = max(radius / spacing, 0.5f);
        float weight = saturate(radius - DOF_MIN_COC) * RingCoverage(ring, radius / spacing) * (0.25f / (1.f - LENS_HOLE * LENS_HOLE)) / (extent * extent);
#ifndef DOF_PHOTO
        weight *= DofShare(saturate(radius / DOF_NEAR_RADIUS));
#endif
        front += float4(color.rgb, 1.f) * weight;
        // Only an estimate: lights count less, they would show as rings of dots.
        const float brightness = max(color.r, max(color.g, color.b));
        surroundings += float4(color.rgb, 1.f) * (saturate(1.f - 2.f * radius) / (1.f + brightness * brightness));
      }
    }
    if (center.a < -DOF_MIN_COC) {
      // Nothing else around: the front itself, it covers the pixel anyway.
      behind = surroundings + front * 0.001f;
      behind /= max(behind.a, 0.0000001f);
    }
    front *= saturate(front.a) / max(front.a, 0.0000001f);
  }

  u_behind[pixel] = behind;
  u_front[pixel] = front;
}
