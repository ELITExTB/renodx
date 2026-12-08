// Screen space GI, half resolution: visibility bitmask indirect lighting after Therrien et al.
// ("Screen Space Indirect Lighting with Visibility Bitmask", 2023), own implementation.
// Per slice the hemisphere around the projected normal is split into 32 sectors; marching away
// from the pixel on both sides, every sample covers the sectors between its front and its back
// (front - thickness) horizon. Sectors a sample covers first see that sample's surface: its
// radiance (gi_prepass: previous frame's scene color, reprojected) is added, weighted by the
// sector share and the cosine to the normal. Output: diffuse light in the units of the game's
// light buffer (cosine weighted mean radiance), alpha = view distance of the pixel.
// Few directions per pixel and frame: the slice angle and the step offsets change every pixel and
// frame (decorrelated), gi_temporal and gi_spatial_a/b average them.
#include "./gi_common.hlsli"

Texture2D<float4> geometry : register(t0);  // gi_prepass: view position, packed normal
Texture2D<float4> light : register(t1);     // gi_prepass: previous frame's color, linear
RWTexture2D<float4> output : register(u0);

static const float GI_THICKNESS = 0.5f;  // meters behind a sample's front that still occlude

uint GiSectorBits(float horizon_min, float horizon_max) {
  const uint start = min(uint(horizon_min * 32.f), 31u);
  const uint count = uint(ceil(saturate(horizon_max - horizon_min) * 32.f));
  const uint mask = (count >= 32u) ? 0xFFFFFFFFu : ((1u << count) - 1u);
  return mask << start;
}

// Slice angle: interleaved gradient noise, moved per frame.
float GiNoiseAngle(uint2 pixel, float frame) {
  const float2 p = float2(pixel) + 5.588238f * frame;
  return frac(52.9829189f * frac(dot(p, float2(0.06711056f, 0.00583715f))));
}

// Step offset: R2 sequence over the pixels plus the golden ratio per frame. Not derived from the
// angle noise: with both from the same pattern every direction got the same step offsets and the
// bounce light formed rings around objects.
float GiNoiseStep(uint2 pixel, float frame) {
  return frac(0.5f + dot(float2(pixel), float2(0.7548776662f, 0.5698402910f)) + 0.6180339887f * frame);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
  uint2 size;
  output.GetDimensions(size.x, size.y);
  if (any(id.xy >= size)) return;

  const float4 center = geometry.Load(int3(id.xy, 0));
  const float3 position = center.xyz;
  if (!GiIsSurface(position)) {
    output[id.xy] = float4(0.f, 0.f, 0.f, 0.f);
    return;
  }
  const float3 normal = GiUnpackNormal(asuint(center.w));
  const float3 view = normalize(-position);

  const uint quality = uint(clamp(CUSTOM_GI_QUALITY, 0.f, 2.f));
  const uint slices = (quality == 2u) ? 2u : 1u;           // 1, 1, 2
  const uint steps = (quality == 0u) ? 6u : (quality == 1u ? 10u : 12u);  // per side
  const float radius = max(CUSTOM_GI_RADIUS, 0.25f);

  // On screen radius: projected size of the world radius at this distance (half res texels).
  const float4 clip = GiTransform(GI_PROJECTION, position);
  const float radius_texels = 0.5f * radius * abs(gi_camera[GI_PROJECTION + 1u].y) / max(clip.w, 1e-3f) / abs(gi_common[1].y);
  if (radius_texels < 1.f) {
    output[id.xy] = float4(0.f, 0.f, 0.f, length(position));
    return;
  }

  const float noise_angle = GiNoiseAngle(id.xy, CUSTOM_FRAME_INDEX);
  const float noise_step = GiNoiseStep(id.xy, CUSTOM_FRAME_INDEX);
  float3 sum = 0.f;

  [loop]
  for (uint slice = 0u; slice < slices; ++slice) {
    const float angle = (float(slice) + noise_angle) * GI_PI / float(slices);
    const float2 direction = float2(cos(angle), sin(angle));  // pixels, y down

    // View space direction of the slice: unproject a point next to the pixel at the same depth
    // (no assumption about the axes of the game's view space).
    float4 offset_clip = clip;
    offset_clip.xy += direction * gi_common[1].xy * clip.w;
    const float4 offset_view = GiTransform(GI_INVERSE_PROJECTION, offset_clip.xyz / offset_clip.w);
    const float3 direction_view = normalize(offset_view.xyz / offset_view.w - position);

    const float3 axis = normalize(cross(direction_view, view));
    const float3 ortho = cross(view, axis);
    const float3 projected_normal = normal - axis * dot(normal, axis);
    const float projected_length = length(projected_normal);
    if (projected_length < 1e-4f) continue;
    const float cos_normal = saturate(dot(projected_normal, view) / projected_length);
    const float normal_angle = sign(dot(projected_normal, ortho)) * acos(cos_normal);

    uint occlusion = 0u;
    [unroll]
    for (int side = -1; side <= 1; side += 2) {
      // Each side its own offset (golden ratio apart), so the two halves don't step in lockstep.
      const float side_offset = frac(noise_step + (side > 0 ? 0.6180339887f : 0.f));
      [loop]
      for (uint step_index = 0u; step_index < steps; ++step_index) {
        float t = (float(step_index) + side_offset) / float(steps);
        t *= t;
        const float distance_texels = max(t * radius_texels, float(step_index) + 1.f);
        const int2 sample_texel = int2(id.xy) + int2(round(direction * distance_texels * float(side)));
        if (any(sample_texel < 0) || any(sample_texel >= int2(size))) break;

        const float4 hit = geometry.Load(int3(sample_texel, 0));
        if (!GiIsSurface(hit.xyz)) continue;
        const float3 delta = hit.xyz - position;
        const float distance_squared = dot(delta, delta);
        if (distance_squared < 1e-6f || distance_squared > radius * radius) continue;
        const float3 sample_direction = delta * rsqrt(distance_squared);

        float2 horizons = float2(dot(sample_direction, view), dot(normalize(delta - view * GI_THICKNESS), view));
        horizons = acos(clamp(horizons, -1.f, 1.f));
        horizons = saturate((float(side) * -horizons - normal_angle + GI_PI * 0.5f) / GI_PI);
        horizons = (side > 0) ? horizons.yx : horizons.xy;
        const uint bits = GiSectorBits(horizons.x, horizons.y);
        const uint fresh = bits & ~occlusion;
        occlusion |= bits;
        if (fresh == 0u) continue;

        // Only surfaces that face the pixel send light towards it.
        const float3 sample_normal = GiUnpackNormal(asuint(hit.w));
        const float facing = saturate(dot(sample_normal, -sample_direction) * 4.f);
        const float cosine = saturate(dot(normal, sample_direction));
        if (facing * cosine <= 0.f) continue;
        sum += light.Load(int3(sample_texel, 0)).rgb * (float(countbits(fresh)) / 32.f * cosine * facing);
      }
    }
  }

  // Sectors are uniform in angle, so a hemisphere of uniform radiance L sums to L * 2 / pi per slice.
  sum *= GI_PI * 0.5f / float(slices);
  output[id.xy] = float4(sum, length(position));
}
