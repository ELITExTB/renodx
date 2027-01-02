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
RWTexture2D<float4> u_behind : register(u0);
RWTexture2D<float4> u_front : register(u1);

static const uint MAX_RINGS = 5u;
static const float MAX_LEVEL = 4.f;  // dof.hpp MIPS

// Rings of 8, 16, 24 .. samples around the center: all stand for the same area, (pi / 4) * spacing^2.
uint RingCount(float radius) {
  return clamp((uint)ceil(radius * 0.5f), 1u, MAX_RINGS);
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

  [branch]
  if (center.a > DOF_MIN_COC) {
    const uint rings = RingCount(center.a);
    const float spacing = center.a / (rings + 0.5f);
    const float level = clamp(log2(spacing), 0.f, MAX_LEVEL);
    const float2 last = LastPosition(level);
    // The center at the samples' level too, else a small light leaves a bright dot in the middle of its disc.
    const float4 middle = t_color.SampleLevel(s_linear_clamp, min(position, last) / texture_size, level);
    behind = float4((middle.a > 0.5f * center.a ? middle.rgb : center.rgb), 1.f);
    for (uint ring = 1u; ring <= rings; ++ring) {
      for (uint i = 0u; i < 8u * ring; ++i) {
        const float2 uv = min(position + RingOffset(ring, i, spacing), last) / texture_size;
        const float4 color = t_color.SampleLevel(s_linear_clamp, uv, level);
        // What is farther away doesn't blur over what is closer. Smaller discs aren't made brighter for their size:
        // at the edge of something sharp that gave it a halo.
        behind += float4(color.rgb, 1.f) * saturate(min(color.a, center.a) / spacing - ring + 0.5f);
      }
    }
    behind /= behind.a;
  }

  [branch]
  if (front_radius > DOF_MIN_COC) {
    const uint rings = RingCount(front_radius);
    const float spacing = front_radius / (rings + 0.5f);
    const float level = clamp(log2(spacing), 0.f, MAX_LEVEL);
    const float2 last = LastPosition(level);
    float4 surroundings = 0.f;
    for (uint ring = 0u; ring <= rings; ++ring) {
      for (uint i = 0u; i < max(8u * ring, 1u); ++i) {
        const float2 uv = min(position + RingOffset(max(ring, 1u), i, (ring == 0u ? 0.f : spacing)), last) / texture_size;
        const float4 color = t_color.SampleLevel(s_linear_clamp, uv, level);
        const float radius = -color.a;
        // The share of the sample's light that ends up in one sample's area.
        const float extent = max(radius / spacing, 0.5f);
        float weight = saturate(radius - DOF_MIN_COC) * saturate(radius / spacing - ring + 0.5f) * 0.25f / (extent * extent);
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
