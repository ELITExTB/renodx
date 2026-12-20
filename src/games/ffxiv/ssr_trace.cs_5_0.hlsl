// Screen space reflections, trace (half res, stage 2b). Each half res texel traces one of its 2x2
// full res pixels (a different one each frame, SsrTracedPixel): one ray, the mirror direction on
// surfaces smoother than SSR_MIRROR_ROUGHNESS, else sampled from GGX's visible normals (VNDF), across
// the screen (perspective correct between its projected ends), traversed through the Hi-Z pyramid
// (ssr_hiz_*, ideas from AMD FidelityFX SSSR): cells entirely in front of their closest surface or
// entirely behind their farthest surface's thickness are skipped whole, at the pixel level the ray
// is tested exactly against the game's view positions. A hit takes the previous frame's scene color
// at the hit surface (reprojected, scene_color.hpp), only if last frame saw the same surface there
// (last frame's view positions, ssr.hpp; else the reprojection reads what was next to or behind it:
// in motion, a thin dark branch took the bright wall behind it). Outputs (half res), read by
// ssr_resolve:
//   traced_color:   rgb = color * confidence, a = confidence,
//   traced_ray:     xy = direction (octahedral, view space), z = hit distance (0 miss, -1 no ray),
//                   w = the direction's pdf (-1 mirror ray),
//   traced_surface: xy = reflection normal (octahedral), z = roughness, w = 1 (0: no reflection).
// Depth comparisons in clip w (view depth): linear in 1/w across the screen, no square roots.
#include "./ssr_common.hlsli"

Texture2D<float4> view_position : register(t0);  // the game's g_SamplerViewPosition
Texture2D<float4> gbuffer : register(t1);        // the game's G-buffer 0: world normal + 0.5
Texture2D<float4> gbuffer1 : register(t2);       // the game's G-buffer 1: .x specular, .y roughness, .w wetness
Texture2D<float4> radiance : register(t3);       // previous frame's scene color (sqrt encoded, mips)
Texture2D<float4> gbuffer4 : register(t4);       // the game's G-buffer 4: reflection normal (see main)
Texture2D<float2> hiz : register(t5);            // Hi-Z levels 1.. (ssr_common.hlsli)
Texture2D<float4> previous_position : register(t6);  // last frame's view positions (previous_positions.hpp), unbound without
Texture2D<uint> tiles : register(t7);  // ssr_hiz_build's tile marks: unmarked tiles aren't traced or written
SamplerState linear_clamp : register(s15);  // Fast Rough Rays: the filtered scene color fetch
RWTexture2D<float4> traced_color : register(u0);
RWTexture2D<float4> traced_ray : register(u1);
RWTexture2D<float4> traced_surface : register(u2);

static const float SSR_MAX_LENGTH = 200.f;   // meters along the ray
// Fast Rough Rays (CUSTOM_SSR_FAST_ROUGH, an A/B test of Melchior's ideas): from roughness 0.15 to
// the max roughness the search limit falls to half and the range to SSR_ROUGH_LENGTH; from
// SSR_COARSE_ROUGHNESS a hit is accepted on a Hi-Z level 1 cell (2x2 pixels) instead of descending
// to its pixels; rough hits read the scene color with one trilinear sample. Rough rays are
// resolved over 6x6 pixels, averaged over frames and blurred over up to 9x9: the pixel precision
// isn't visible there. Mirror rays (no pdf) are unchanged.
static const float SSR_ROUGH_LENGTH = 80.f;
static const float SSR_COARSE_ROUGHNESS = 0.25f;
// Surface thickness behind the depth seen in a pixel, growing with the distance the ray travelled
// (as the game's trace 0xD6B8B50C): full up to the first value, fading out at the second.
float2 SsrThickness(float scene_depth, float start_depth) {
  const float travel = max(1.f, abs(scene_depth - start_depth));
  return float2(0.15f + 0.04f * travel, 0.45f + 0.08f * travel);
}

// Share of a rough ray's cone footprint it reads prefiltered from the scene color's mips: the
// resolve and the frame average gather about 9 x 24 rays, so each one covers 1/16 of the cone's
// diameter (the whole cone would blur twice).
static const float SSR_CONE_SHARE = 1.f / 16.f;

// Scene color (sqrt encoded) at a full res pixel position (pixel centers at x + 0.5) in a mip,
// bilinear by hand (no sampler in the compute stage). Scaled by the mip's actual size: odd sizes
// round down (1080 -> 67 at mip 4, not 67.5), a plain / 2^mip drifted towards the bottom edge.
float3 SsrRadiance(float2 pixel, float2 full_size, uint mip) {
  uint width, height, levels;
  radiance.GetDimensions(mip, width, height, levels);
  const float2 p = pixel / full_size * float2(width, height) - 0.5f;
  const int2 base = int2(floor(p));
  const float2 f = p - float2(base);
  const int2 last = int2(width, height) - 1;
  const float3 top = lerp(radiance.Load(int3(clamp(base, 0, last), mip)).rgb,
                          radiance.Load(int3(clamp(base + int2(1, 0), 0, last), mip)).rgb, f.x);
  const float3 bottom = lerp(radiance.Load(int3(clamp(base + int2(0, 1), 0, last), mip)).rgb,
                             radiance.Load(int3(clamp(base + 1, 0, last), mip)).rgb, f.x);
  return max(lerp(top, bottom, f.y), 0.f);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
  uint2 half_size;
  traced_color.GetDimensions(half_size.x, half_size.y);
  if (any(id.xy >= half_size)) return;
  uint2 size;
  view_position.GetDimensions(size.x, size.y);
  const uint2 traced_pixel = SsrTracedPixel(id.xy, size);
  if (tiles.Load(int3(traced_pixel >> 3u, 0)) == 0u) return;  // no surface there: not read (ssr_resolve)
  traced_color[id.xy] = 0.f;
  traced_ray[id.xy] = float4(0.f, 0.f, -1.f, 0.f);
  traced_surface[id.xy] = 0.f;

  uint2 previous_size;
  previous_position.GetDimensions(previous_size.x, previous_size.y);
  const bool has_previous = all(previous_size == size);
  SsrSurface surface;
  if (!SsrLoadSurface(view_position, gbuffer, gbuffer1, gbuffer4, int2(traced_pixel), surface)) return;
  traced_surface[id.xy] = float4(SsrOctEncode(surface.normal), surface.roughness, 1.f);
  const float3 position = surface.position;
  const float3 normal = surface.normal;
  const float roughness = surface.roughness;
  const float3 view = normalize(-position);

  // Direction: the mirror ray on near mirrors, else GGX VNDF (grazing tail trimmed, u2 * 0.85: there
  // 1 / pdf explodes). Noise: interleaved gradient noise for the angle, R2 for the radius, both
  // moving per frame (the resolve and later the temporal pass average them).
  float pdf = -1.f;
  float3 direction = reflect(-view, normal);
  if (roughness >= SSR_MIRROR_ROUGHNESS) {
    // On the half res texel (on the traced pixel, 2 apart, R2 fell into a 2 column pattern:
    // 2 * 0.7549 ~ 1.5), IGN's frame shift on the position (as gi_main; added after the hash, u1
    // and u2 advanced in lockstep every 4 frames).
    const float2 p = float2(id.xy);
    const float u1 = frac(52.9829189f * frac(dot(p + 5.588238f * CUSTOM_FRAME_INDEX, float2(0.06711056f, 0.00583715f))));
    const float u2 = frac(0.5f + dot(p, float2(0.7548776662f, 0.5698402910f)) + 0.3247179572f * CUSTOM_FRAME_INDEX);
    const float alpha = roughness * roughness;
    direction = SsrSampleVndf(view, normal, alpha, u1, u2 * 0.85f, pdf);
    // Below the surface (reflection or geometric normal): once more, closer to the normal.
    if (dot(direction, normal) <= 1e-3f || dot(direction, surface.geometric) <= -0.05f) {
      direction = SsrSampleVndf(view, normal, alpha, frac(u1 + 0.5f), u2 * 0.85f * 0.25f, pdf);
      if (dot(direction, normal) <= 1e-3f || dot(direction, surface.geometric) <= -0.05f) return;  // no ray
    }
  }
  traced_ray[id.xy] = float4(SsrOctEncode(direction), 0.f, pdf);  // a miss until hit

  // Start slightly off the surface (grazing self hits), end in front of the camera (clip w > 0);
  // both ends projected to pixels.
  const float3 origin = position + normal * (0.02f + length(position) * 0.002f);
  const float4 clip_start = GiTransform(GI_PROJECTION, origin);
  const float min_w = 0.05f;
  if (clip_start.w <= min_w) return;  // at the near plane (camera in a wall): the clip below would invert
  const bool fast_rough = CUSTOM_SSR_FAST_ROUGH != 0.f && pdf > 0.f;
  const float rough_share = fast_rough
                                ? saturate((roughness - 0.15f) / max(CUSTOM_SSR_MAX_ROUGHNESS - 0.15f, 0.05f))
                                : 0.f;
  const float max_length = lerp(SSR_MAX_LENGTH, SSR_ROUGH_LENGTH, rough_share);
  const bool coarse_hits = fast_rough && roughness >= SSR_COARSE_ROUGHNESS;
  float ray_length = max_length;
  float4 clip_end = GiTransform(GI_PROJECTION, origin + direction * ray_length);
  if (clip_end.w < min_w) {
    ray_length *= (clip_start.w - min_w) / (clip_start.w - clip_end.w);
    clip_end = GiTransform(GI_PROJECTION, origin + direction * ray_length);
  }
  const float2 pixel_start = GiClipToPixel(clip_start);
  const float2 pixel_delta = GiClipToPixel(clip_end) - pixel_start;

  // Part of the segment on screen, both ends clipped (the start biased along the normal can lie
  // off screen near the borders).
  const float2 inv_delta = float2(pixel_delta.x != 0.f ? 1.f / pixel_delta.x : 0.f,
                                  pixel_delta.y != 0.f ? 1.f / pixel_delta.y : 0.f);
  float enter_screen = 0.f;
  float on_screen = 1.f;
  [unroll]
  for (uint axis = 0u; axis < 2u; ++axis) {
    const float low = 0.5f;
    const float high = float(size[axis]) - 0.5f;
    if (pixel_delta[axis] > 0.f) {
      enter_screen = max(enter_screen, (low - pixel_start[axis]) * inv_delta[axis]);
      on_screen = min(on_screen, (high - pixel_start[axis]) * inv_delta[axis]);
    } else if (pixel_delta[axis] < 0.f) {
      enter_screen = max(enter_screen, (high - pixel_start[axis]) * inv_delta[axis]);
      on_screen = min(on_screen, (low - pixel_start[axis]) * inv_delta[axis]);
    } else if (pixel_start[axis] < low || pixel_start[axis] > high) {
      on_screen = 0.f;
    }
  }
  // Iteration limit (cells visited); most rays end far earlier.
  const uint max_iterations = uint(float((CUSTOM_SSR_QUALITY >= 2.f) ? 160u : ((CUSTOM_SSR_QUALITY >= 1.f) ? 96u : 48u))
                                   * (1.f - 0.5f * rough_share));
  // The first 2 pixels are skipped: there the ray still sees its own surface.
  const float first_s = max(enter_screen, 2.f / max(length(pixel_delta), 1e-3f));
  if (first_s >= on_screen) return;

  // Perspective correct: 1 / w (k) is linear across the screen, w is the ray's depth.
  const float start_k = 1.f / clip_start.w;
  const float delta_k = 1.f / clip_end.w - start_k;
  const float inv_delta_k = delta_k != 0.f ? 1.f / delta_k : 0.f;
  const float start_depth = clip_start.w;

  uint level = 0u;
  float s = first_s;
  float hit_s = -1.f;
  int2 hit_pixel = 0;
  [loop]
  for (uint i = 0u; i < max_iterations; ++i) {
    if (s >= on_screen) break;
    const float cell_size = float(1u << level);
    const float inv_cell_size = asfloat((127u - level) << 23u);  // 2^-level, exact
    // The cell the ray is in, a point on an edge counting to the cell it enters; within 0.001 px
    // of an edge it already counts as entered, so float rounding at s_exit (a ray nearly parallel
    // to an axis moves less than an ulp per step there) can't keep it in the old cell.
    const float2 scaled = (pixel_start + pixel_delta * s) * inv_cell_size;
    const float tolerance = 1e-3f * inv_cell_size;
    const float2 cell = float2(pixel_delta.x < 0.f ? ceil(scaled.x - tolerance) - 1.f : floor(scaled.x + tolerance),
                               pixel_delta.y < 0.f ? ceil(scaled.y - tolerance) - 1.f : floor(scaled.y + tolerance));
    // Where the ray leaves the cell.
    float s_exit = on_screen;
    [unroll]
    for (uint axis = 0u; axis < 2u; ++axis) {
      if (pixel_delta[axis] > 0.f) s_exit = min(s_exit, ((cell[axis] + 1.f) * cell_size - pixel_start[axis]) * inv_delta[axis]);
      if (pixel_delta[axis] < 0.f) s_exit = min(s_exit, (cell[axis] * cell_size - pixel_start[axis]) * inv_delta[axis]);
    }
    s_exit = max(s_exit, s);
    const float k_enter = start_k + delta_k * s;
    const float k_exit = start_k + delta_k * s_exit;

    [branch] if (level == 0u) {
      // A pixel: the part of the ray inside it that lies between the surface and its thickness
      // behind (1 / w between k_back and k_front) is a hit; the hit point is its frontmost end
      // (where a ray going away enters it, a ray coming closer leaves it).
      const int2 pixel = clamp(int2(cell), 0, int2(size) - 1);
      const float3 scene = view_position.Load(int3(pixel, 0)).xyz;
      [branch] if (GiIsSurface(scene)) {
        const float scene_depth = SsrDepth(scene);
        const float k_front = 1.f / scene_depth;
        [branch] if (min(k_enter, k_exit) <= k_front) {  // else in front of it across the whole pixel
          const float k_back = 1.f / (scene_depth + SsrThickness(scene_depth, start_depth).y);
          float band_start = s;
          float band_end = s_exit;
          if (delta_k != 0.f) {
            const float s_front = (k_front - start_k) * inv_delta_k;
            const float s_back = (k_back - start_k) * inv_delta_k;
            band_start = max(band_start, min(s_front, s_back));
            band_end = min(band_end, max(s_front, s_back));
          } else if (start_k > k_front || start_k <= k_back) {
            band_end = -1.f;
          }
          if (band_start <= band_end) {
            const float candidate_s = (delta_k > 0.f) ? band_end : band_start;
            if (start_k + delta_k * candidate_s > k_back) {  // not just touching the band's back
              hit_s = candidate_s;
              hit_pixel = pixel;
              break;
            }
          }
        }
      }
      // In front of it, sky or passed behind it: on to the next pixel, try coarser again.
      s = s_exit;
      level = 1u;
      continue;
    }

    // A cell of the pyramid: skipped whole if the ray stays in front of its closest surface (or
    // it is sky only) or behind its farthest surface's thickness (thickness grows with depth, so
    // the farthest bounds them all); else finer.
    const uint2 level_size = max(size >> level, 1u);
    const float2 bounds = hiz.Load(int3(min(uint2(cell), level_size - 1u), level - 1u));
    bool skip = min(k_enter, k_exit) > bounds.x;
    if (!skip && bounds.y < 1e30f) {
      const float far_depth = 1.f / bounds.y;
      skip = max(k_enter, k_exit) < 1.f / (far_depth + SsrThickness(far_depth, start_depth).y);
    }
    if (skip) {
      s = s_exit;
      level = min(level + 1u, SSR_HIZ_LEVELS);
      continue;
    }
    // Fast Rough Rays: a level 1 cell without sky is hit like a pixel, between its closest surface
    // and its farthest one's thickness; the hit pixel is the cell's pixel at that point of the ray
    // (a surface, else on to the pixels as usual).
    [branch] if (coarse_hits && level == 1u && bounds.y < 1e30f) {
      const float far_depth = 1.f / bounds.y;
      const float k_front = bounds.x;
      const float k_back = 1.f / (far_depth + SsrThickness(far_depth, start_depth).y);
      float band_start = s;
      float band_end = s_exit;
      if (delta_k != 0.f) {
        const float s_front = (k_front - start_k) * inv_delta_k;
        const float s_back = (k_back - start_k) * inv_delta_k;
        band_start = max(band_start, min(s_front, s_back));
        band_end = min(band_end, max(s_front, s_back));
      } else if (start_k > k_front || start_k <= k_back) {
        band_end = -1.f;
      }
      if (band_start <= band_end) {
        const float candidate_s = (delta_k > 0.f) ? band_end : band_start;
        const int2 first_pixel = int2(cell) * 2;
        const int2 pixel = clamp(int2(floor(pixel_start + pixel_delta * candidate_s)), first_pixel, first_pixel + 1);
        if (start_k + delta_k * candidate_s > k_back && GiIsSurface(view_position.Load(int3(min(pixel, int2(size) - 1), 0)).xyz)) {
          hit_s = candidate_s;
          hit_pixel = min(pixel, int2(size) - 1);
          break;
        }
      }
    }
    // Going away and still in front: on to the closest surface's depth first.
    // (Clamped to the cell: with a tiny delta_k the rounded plane crossing can lie far behind it.)
    if (delta_k < 0.f && k_enter > bounds.x) s = clamp((bounds.x - start_k) * inv_delta_k, s, s_exit);
    --level;
  }
  if (hit_s < 0.f) return;

  const float3 hit = view_position.Load(int3(hit_pixel, 0)).xyz;
  // Back faces (the ray entered a surface from behind): no hit.
  if (dot(GiViewNormal(gbuffer.Load(int3(hit_pixel, 0))), direction) > 0.05f) return;

  // Previous frame's color at the hit surface.
  const float4 clip_previous = GiTransform(GI_PROJECTION_PREV, GiViewToPrevView(hit));
  if (clip_previous.w <= 0.f) return;
  const float2 pixel_previous = GiClipToPixel(clip_previous);
  if (any(pixel_previous < 0.f) || any(pixel_previous >= float2(size))) return;
  // Last frame saw another surface there (or the sky): no color for this hit, the cubemap stays.
  if (has_previous
      && GiReprojectionError(previous_position.Load(int3(int2(pixel_previous), 0)).xyz, GiViewToPrevView(hit)) > 1.f) {
    return;
  }
  // One pixel of the scene stands for the whole cone a rough ray represents: a 1 to 2 px neon tube
  // next to a dark wall read as 0 or 64. Rough rays read the mip matching their share of the cone
  // (half angle about 2 alpha, its diameter at the hit in pixels; trilinear between two levels),
  // mirror rays the pixel itself. The mips average the sqrt encoding, which damps single bright
  // pixels more than areas; the cap falls from 64 (mirrors) to 16 (roughness 0.4).
  const float ray_distance = length(hit - position);
  const float hit_depth = SsrDepth(hit);
  float3 encoded;
  uint width, height, levels;
  radiance.GetDimensions(0u, width, height, levels);
  const float pixels_per_meter = abs(gi_camera[GI_PROJECTION + 1u].y / (hit_depth * gi_common[1].y));
  const float cone_pixels = 4.f * min(roughness * roughness, 0.5f) * ray_distance * pixels_per_meter;
  const float lod = pdf > 0.f ? clamp(log2(max(cone_pixels * SSR_CONE_SHARE, 1.f)), 0.f, float(levels - 1u)) : 0.f;
  [branch] if (lod > 0.f && fast_rough) {
    encoded = max(radiance.SampleLevel(linear_clamp, pixel_previous / float2(width, height), lod).rgb, 0.f);
  } else if (lod > 0.f) {
    const uint mip = uint(lod);
    encoded = lerp(SsrRadiance(pixel_previous, float2(width, height), mip),
                   SsrRadiance(pixel_previous, float2(width, height), min(mip + 1u, levels - 1u)), frac(lod));
  } else {
    encoded = max(radiance.Load(int3(int2(pixel_previous), 0)).rgb, 0.f);
  }
  encoded /= max(gi_common[3].x, 1e-4f);
  const float3 color = min(encoded * encoded, lerp(64.f, 16.f, saturate((roughness - 0.08f) / 0.32f)));  // linear

  // Confidence: the soft end of the thickness, faded towards the screen edges (no information
  // behind them), towards the ray's maximum length and near the roughness limit.
  const float2 thickness = SsrThickness(hit_depth, start_depth);
  float confidence = saturate((thickness.y - (1.f / (start_k + delta_k * hit_s) - hit_depth)) / (thickness.y - thickness.x));
  const float2 uv = (float2(hit_pixel) + 0.5f) / float2(size);
  const float2 edge = min(uv, 1.f - uv);
  confidence *= saturate(min(edge.x, edge.y) / 0.05f);
  confidence *= saturate((max_length - ray_distance) / (max_length * 0.15f));
  confidence *= saturate((CUSTOM_SSR_MAX_ROUGHNESS - roughness) / max(CUSTOM_SSR_MAX_ROUGHNESS * 0.25f, 1e-3f));
  traced_color[id.xy] = float4(color * confidence, confidence);
  traced_ray[id.xy] = float4(SsrOctEncode(direction), max(ray_distance, 1e-3f), pdf);
}
