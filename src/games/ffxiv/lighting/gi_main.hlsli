// Screen space GI, half resolution: visibility bitmask indirect lighting after Therrien et al.
// ("Screen Space Indirect Lighting with Visibility Bitmask", 2023), own implementation.
// Per slice the hemisphere around the projected normal is split into 32 sectors; marching away
// from the pixel on both sides, every sample covers the sectors between its front and its back
// (front - thickness) horizon. Sectors a sample covers first see that sample's surface: its
// radiance (gi_prepass: previous frame's scene color, reprojected) is added, weighted by the
// sector share, the cosine to the normal and the slice's solid angle factor |sin| of the angle to
// the view vector. Output: diffuse light in the units of the game's light buffer (cosine weighted
// mean radiance), alpha = view distance of the pixel.
// Few directions per pixel and frame: the slice angle and the step offsets change every pixel and
// frame (decorrelated), gi_temporal and gi_spatial_a/b average them.
//
// Built twice: gi_main (fixed thickness behind every sample) and gi_main_auto (GI_AUTO_THICKNESS,
// GIThicknessMode Auto): every occluder gets its own thickness from its extent along the slice, as
// in the GT-VBAO main pass (ao_full_main.hlsli, after bjornornorn's and TinyTexel's Shadertoys and
// Musa's MGSV mod, see there): a new occluder starts after a non-surface texel or at a depth jump
// that doesn't continue the slope of 1 / z; its thickness is its length so far (plus half the gap
// before it) times a per side scale (antithetic between the sides), capped; the back reaches at
// least the occluder start's back; consecutive samples of one occluder are joined.
#include "./gi_common.hlsli"

Texture2D<uint4> geometry : register(t0);   // gi_prepass: view position (float bits), packed normal
Texture2D<float4> light : register(t1);     // gi_prepass: previous frame's color, linear
RWTexture2D<float4> output : register(u0);

static const float GI_THICKNESS = 0.5f;  // meters behind a sample's front that still occlude

// Sectors between two horizons (0..1 across the hemisphere): both ends rounded, so neighboring
// surfaces split the sectors between them without gaps or overlap and thin slivers don't count
// as a whole sector.
uint GiSectorBits(float horizon_min, float horizon_max) {
  const uint start = min(uint(round(horizon_min * 32.f)), 32u);
  const uint end = min(uint(round(horizon_max * 32.f)), 32u);
  if (end <= start) return 0u;
  const uint count = end - start;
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

#if GI_AUTO_THICKNESS
// Thickness scale: the R2 sequence with its axes swapped and another per frame step.
float GiNoiseThickness(uint2 pixel, float frame) {
  return frac(0.25f + dot(float2(pixel), float2(0.5698402910f, 0.7548776662f)) + 0.4142135624f * frame);
}
#endif

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
  uint2 size;
  output.GetDimensions(size.x, size.y);
  if (any(id.xy >= size)) return;

  const uint4 center = geometry.Load(int3(id.xy, 0));
  const float3 position = asfloat(center.xyz);
  if (!GiIsSurface(position)) {
    output[id.xy] = float4(0.f, 0.f, 0.f, 0.f);
    return;
  }
  const float3 view = normalize(-position);
  float3 normal = GiUnpackNormal(center.w);
  // Normals facing away from the camera (two sided foliage, normal maps): bent towards it, as in
  // ao_full_main; the small bias keeps a normal exactly opposite the view from becoming zero.
  const float normal_dot_view = dot(normal, view);
  if (normal_dot_view < 0.f) normal = normalize(normal + (1e-3f - normal_dot_view) * view);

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
#if GI_AUTO_THICKNESS
  const float noise_thickness = GiNoiseThickness(id.xy, CUSTOM_FRAME_INDEX);
  const float max_thickness = min(radius, 4.f);
  const float meters_per_texel = radius / radius_texels;  // at the pixel's depth
#endif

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
    // Positive towards side +1 (ortho points along +direction_view), like the horizons below.
    const float normal_angle = (dot(projected_normal, ortho) < 0.f ? -1.f : 1.f) * acos(cos_normal);

    uint occlusion = 0u;
#if GI_AUTO_THICKNESS
    const float2 cross_dir = float2(-direction.y, direction.x);
    const float scale_positive = exp2(1.4f * frac(noise_thickness + float(slice) * 0.618034f) - 0.7f);  // 0.62 .. 1.62
#endif
    [unroll]
    for (int side = -1; side <= 1; side += 2) {
      // Each side its own offset (golden ratio apart), so the two halves don't step in lockstep.
      const float side_offset = frac(noise_step + (side > 0 ? 0.6180339887f : 0.f));
#if GI_AUTO_THICKNESS
      // Occluder state of this side.
      const float thickness_scale = side > 0 ? scale_positive : 1.f / scale_positive;
      float3 start = position;
      float3 previous_point = position;
      float previous_slope = 0.f;
      float previous_coord = 0.f;   // texel position along the slice of the last sample
      float previous_offset = 0.f;  // and off it (rounded to texels)
      float previous_error = 0.f;
      float last_front_cos = 2.f;   // > 1: no previous sample to join
      float skipped_run = 0.f;
      uint slope_samples = 1u;
      bool separated = false;
#endif
      [loop]
      for (uint step_index = 0u; step_index < steps; ++step_index) {
        float t = (float(step_index) + side_offset) / float(steps);
        t *= t;
        const float distance_texels = max(t * radius_texels, float(step_index) + 1.f);
        const int2 sample_texel = int2(id.xy) + int2(round(direction * distance_texels * float(side)));
        if (any(sample_texel < 0) || any(sample_texel >= int2(size))) break;

        const uint4 hit = geometry.Load(int3(sample_texel, 0));
        const float3 hit_position = asfloat(hit.xyz);
#if GI_AUTO_THICKNESS
        // Where the sample is along and off the slice (texel centers, rounded off the line).
        const float2 texel_offset = float2(sample_texel - int2(id.xy));
        const float coord = float(side) * dot(texel_offset, direction);
        if (coord <= previous_coord + 0.25f) continue;  // the same texel as the step before
        const float inv_gap = 1.f / (coord - previous_coord);
        const float cross_offset = dot(texel_offset, cross_dir);
        const float snap_error = min(abs(cross_offset - previous_offset) * inv_gap, 0.25f);
        previous_coord = coord;
        previous_offset = cross_offset;
        if (!GiIsSurface(hit_position)) {  // no surface: the next sample starts a new occluder
          separated = true;
          slope_samples = 0u;
          previous_error = 0.f;
          last_front_cos = 2.f;
          continue;
        }
        // A new occluder: after a non-surface texel, or a step mostly along the view ray that
        // doesn't continue the slope (in 1 / z, affine in screen space on a plane) of the two before.
        const float3 step_offset = hit_position - previous_point;
        const float along_view = dot(step_offset, view);
        const float3 across = step_offset - along_view * view;
        const float slope = (1.f / hit_position.z - 1.f / previous_point.z) * inv_gap;
        const bool along_surface = slope_samples >= 2u
                                   && abs(slope - previous_slope)
                                          <= (0.25f + snap_error + previous_error) * max(abs(slope), abs(previous_slope));
        previous_slope = slope;
        previous_error = snap_error;
        slope_samples = min(slope_samples + 1u, 2u);
        // Steeper than about 26 degrees to the view ray (scaled with the thickness scale).
        const bool depth_jump = along_view * along_view > 4.263158f * thickness_scale * thickness_scale * dot(across, across);
        const bool starts = separated || (!along_surface && depth_jump);
        separated = false;
        if (starts) {
          start = hit_position;
          skipped_run = 0.5f / inv_gap * meters_per_texel * (hit_position.z / position.z);
        }
        previous_point = hit_position;
        const float3 delta = hit_position - position;
        const float distance_squared = dot(delta, delta);
        if (distance_squared < 1e-6f || distance_squared > radius * radius) {
          last_front_cos = 2.f;
          continue;
        }
#else
        if (!GiIsSurface(hit_position)) continue;
        const float3 delta = hit_position - position;
        const float distance_squared = dot(delta, delta);
        if (distance_squared < 1e-6f || distance_squared > radius * radius) continue;
#endif
        const float3 sample_direction = delta * rsqrt(distance_squared);

        // Front and back (thickness behind the sample) horizon, as angles from the view vector:
        // positive on side +1, negative on side -1, mapped to 0..1 across the hemisphere around the
        // normal. The back angle is the larger one, so the order flips on side -1.
        const float front_cos = dot(sample_direction, view);
#if GI_AUTO_THICKNESS
        // The back pushed along the sample's own view ray, at least as far as the occluder
        // start's back; joined to the previous sample of the same occluder from its front on.
        const float thickness = min(thickness_scale * (skipped_run + length(hit_position - start)), max_thickness);
        const float3 own_back = hit_position * (1.f + thickness * rsqrt(max(dot(hit_position, hit_position), 1e-8f))) - position;
        const float3 start_back = start * (1.f + thickness * rsqrt(max(dot(start, start), 1e-8f))) - position;
        const float2 back_cos2 = float2(dot(own_back, view), dot(start_back, view))
                                 * rsqrt(max(float2(dot(own_back, own_back), dot(start_back, start_back)), 1e-8f));
        const bool joined = !starts && last_front_cos <= 1.f;
        const float join_cos = last_front_cos;
        last_front_cos = front_cos;
        const float front_joined = joined ? max(front_cos, join_cos) : front_cos;
        // The sample lights only its own part (front to its own back); the hidden back extension
        // to the start's back only occludes (else it sends the start's light from behind the
        // occluder: flickering lit specks on shaded pillars, see Musa's README).
        const float own_back_cos = min(back_cos2.x, joined ? join_cos : 1.f);
        const float back_cos = min(own_back_cos, back_cos2.y);
        const float front_angle = GiFastAcos(clamp(front_joined, -1.f, 1.f));
        float2 horizons = float2(front_angle, GiFastAcos(clamp(back_cos, -1.f, 1.f)));
        float2 lit_horizons = float2(front_angle, GiFastAcos(clamp(own_back_cos, -1.f, 1.f)));
        lit_horizons = saturate((float(side) * lit_horizons - normal_angle + GI_PI * 0.5f) / GI_PI);
        lit_horizons = (side > 0) ? lit_horizons.xy : lit_horizons.yx;
        const uint lit_bits = GiSectorBits(lit_horizons.x, lit_horizons.y);
#else
        const float3 back = delta - view * GI_THICKNESS;
        const float back_cos = dot(back * rsqrt(max(dot(back, back), 1e-8f)), view);
        float2 horizons = float2(GiFastAcos(clamp(front_cos, -1.f, 1.f)), GiFastAcos(clamp(back_cos, -1.f, 1.f)));
#endif
        horizons = saturate((float(side) * horizons - normal_angle + GI_PI * 0.5f) / GI_PI);
        horizons = (side > 0) ? horizons.xy : horizons.yx;
        const uint bits = GiSectorBits(horizons.x, horizons.y);
#if GI_AUTO_THICKNESS
        const uint fresh = bits & lit_bits & ~occlusion;
#else
        const uint fresh = bits & ~occlusion;
#endif
        occlusion |= bits;
        if (fresh == 0u) continue;

        // Only surfaces that face the pixel send light towards it.
        const float3 sample_normal = GiUnpackNormal(hit.w);
        const float facing = saturate(dot(sample_normal, -sample_direction) * 4.f);
        const float cosine = saturate(dot(normal, sample_direction));
        // Solid angle of the slice: |sin| of the angle to the view vector.
        const float sine = sqrt(saturate(1.f - front_cos * front_cos));
        const float weight = float(countbits(fresh)) / 32.f * cosine * facing * sine;
        if (weight <= 0.f) continue;
        sum += light.Load(int3(sample_texel, 0)).rgb * weight;
      }
    }
  }

  // Sectors are uniform in angle (pi per slice); with cosine and |sin| a hemisphere of uniform
  // radiance L sums to L / pi per slice at every normal (cosine weighted mean radiance).
  sum *= GI_PI / float(slices);
  output[id.xy] = float4(sum, length(position));
}
