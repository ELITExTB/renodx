// Screen space GI, half resolution: visibility bitmask indirect lighting after Therrien et al.
// ("Screen Space Indirect Lighting with Visibility Bitmask", 2023), own implementation.
// Per slice the hemisphere around the projected normal is split into 32 sectors; marching away
// from the pixel on both sides, every sample covers the sectors between its front and its back
// (front - thickness) horizon. Sectors a sample covers first see that sample's surface: its
// radiance (previous frame's scene color, reprojected) is added, weighted by the sector share and
// the cosine to the normal. Output: diffuse light in the units of the game's light buffer
// (cosine weighted mean radiance), alpha = view distance of the pixel.
#include "./gi_common.hlsli"

Texture2D<float4> view_position : register(t0);  // the game's g_SamplerViewPosition (full res)
Texture2D<float4> gbuffer : register(t1);        // the game's G-buffer 0: world normal + 0.5
Texture2D<float4> radiance : register(t2);       // previous frame's scene color (sqrt encoded)
RWTexture2D<float4> output : register(u0);

static const float GI_THICKNESS = 0.5f;  // meters behind a sample's front that still occlude

uint GiSectorBits(float horizon_min, float horizon_max) {
  const uint start = min(uint(horizon_min * 32.f), 31u);
  const uint count = uint(ceil(saturate(horizon_max - horizon_min) * 32.f));
  const uint mask = (count >= 32u) ? 0xFFFFFFFFu : ((1u << count) - 1u);
  return mask << start;
}

float GiNoise(uint2 pixel, float frame) {
  // Interleaved gradient noise, moved per frame for the temporal filter.
  const float2 p = float2(pixel) + 5.588238f * frame;
  return frac(52.9829189f * frac(dot(p, float2(0.06711056f, 0.00583715f))));
}

float3 GiRadiance(float3 view_pos, uint2 radiance_size) {
  const float4 clip = GiTransform(GI_PROJECTION_PREV, GiViewToPrevView(view_pos));
  if (clip.w <= 0.f) return 0.f;
  const float2 pixel = GiClipToPixel(clip);
  if (any(pixel < 0.f) || any(pixel >= float2(radiance_size))) return 0.f;
  const float3 encoded = max(radiance.Load(int3(int2(pixel), 0)).rgb, 0.f);
  const float3 color = encoded / max(gi_common[3].x, 1e-4f);
  // Squared back to linear; capped so single bright texels (sun glints, lamps) don't sparkle.
  return min(color * color, 16.f);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
  uint2 size;
  output.GetDimensions(size.x, size.y);
  if (any(id.xy >= size)) return;
  uint2 full_size;
  view_position.GetDimensions(full_size.x, full_size.y);
  uint2 radiance_size;
  radiance.GetDimensions(radiance_size.x, radiance_size.y);

  const int2 pixel = min(GiFullPixel(id.xy), int2(full_size) - 1);
  const float3 position = view_position.Load(int3(pixel, 0)).xyz;
  if (!GiIsSurface(position)) {
    output[id.xy] = float4(0.f, 0.f, 0.f, 0.f);
    return;
  }
  const float3 normal = GiViewNormal(gbuffer.Load(int3(pixel, 0)));
  const float3 view = normalize(-position);

  const uint quality = uint(clamp(CUSTOM_GI_QUALITY, 0.f, 2.f));
  const uint slices = quality + 1u;           // 1, 2, 3
  const uint steps = 6u + quality * 3u;       // 6, 9, 12 per side
  const float radius = max(CUSTOM_GI_RADIUS, 0.25f);

  // On screen radius: projected size of the world radius at this distance (pixels).
  const float4 clip = GiTransform(GI_PROJECTION, position);
  const float radius_pixels = radius * abs(gi_camera[GI_PROJECTION + 1u].y) / max(clip.w, 1e-3f) / abs(gi_common[1].y);
  if (radius_pixels < 1.f) {
    output[id.xy] = float4(0.f, 0.f, 0.f, length(position));
    return;
  }

  const float noise_angle = GiNoise(id.xy, CUSTOM_FRAME_INDEX);
  const float noise_step = GiNoise(id.xy + 17u, CUSTOM_FRAME_INDEX + 7.f);
  float3 light = 0.f;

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
      [loop]
      for (uint step_index = 0u; step_index < steps; ++step_index) {
        float t = (float(step_index) + noise_step) / float(steps);
        t *= t;
        const float distance_pixels = max(t * radius_pixels, float(step_index) + 1.f);
        const int2 sample_pixel = pixel + int2(round(direction * distance_pixels * float(side)));
        if (any(sample_pixel < 0) || any(sample_pixel >= int2(full_size))) break;

        const float3 sample_position = view_position.Load(int3(sample_pixel, 0)).xyz;
        const float3 delta = sample_position - position;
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
        const float3 sample_normal = GiViewNormal(gbuffer.Load(int3(sample_pixel, 0)));
        const float facing = saturate(dot(sample_normal, -sample_direction) * 4.f);
        const float cosine = saturate(dot(normal, sample_direction));
        if (facing * cosine <= 0.f) continue;
        light += GiRadiance(sample_position, radiance_size) * (float(countbits(fresh)) / 32.f * cosine * facing);
      }
    }
  }

  // Sectors are uniform in angle, so a hemisphere of uniform radiance L sums to L * 2 / pi per slice.
  light *= GI_PI * 0.5f / float(slices);
  output[id.xy] = float4(light, length(position));
}
