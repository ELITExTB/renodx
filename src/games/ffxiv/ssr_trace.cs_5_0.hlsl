// Screen space reflections, trace (full res). Per pixel one ray in the mirror direction across the
// screen (perspective correct between its projected ends), traversed through the Hi-Z pyramid
// (ssr_hiz_*, ideas from AMD FidelityFX SSSR): cells entirely in front of their closest surface
// or entirely behind their farthest surface's thickness are skipped whole, at the pixel level the
// ray is tested exactly against the game's view positions. A hit takes the previous frame's scene
// color at the hit surface (reprojected, scene_color.hpp), only if last frame saw the same surface
// there (last frame's view positions, ssr.hpp; else the reprojection reads what was next to or
// behind it: in motion, a thin dark branch took the bright wall behind it). Output:
//   traced (mip 0 of the pyramid): rgb = color * confidence, a = confidence (premultiplied, so the
//     downsampled mips average the hits and their coverage),
//   blur: the pyramid level the composite reads here: the footprint of the roughness' reflection
//     lobe at the hit, seen from the camera (virtual image distance); without a hit a small level
//     by roughness, so isolated misses on rough surfaces read their neighbors' hits.
// Rougher surfaces than CUSTOM_SSR_MAX_ROUGHNESS and sky write 0: the cubemap stays.
// Depth comparisons in clip w (view depth): linear in 1/w across the screen, no square roots.
#include "./ssr_common.hlsli"

Texture2D<float4> view_position : register(t0);  // the game's g_SamplerViewPosition
Texture2D<float4> gbuffer : register(t1);        // the game's G-buffer 0: world normal + 0.5
Texture2D<float4> gbuffer1 : register(t2);       // the game's G-buffer 1: .x specular, .y roughness, .w wetness
Texture2D<float4> radiance : register(t3);       // previous frame's scene color (sqrt encoded)
Texture2D<float4> gbuffer4 : register(t4);       // the game's G-buffer 4: reflection normal (see main)
Texture2D<float2> hiz : register(t5);            // Hi-Z levels 1.. (ssr_common.hlsli)
Texture2D<float4> previous_position : register(t6);  // last frame's view positions (ssr.hpp), unbound without
RWTexture2D<float4> traced : register(u0);
RWTexture2D<float> blur : register(u1);

static const float SSR_MAX_LENGTH = 200.f;   // meters along the ray
// Surface thickness behind the depth seen in a pixel, growing with the distance the ray travelled
// (as the game's trace 0xD6B8B50C): full up to the first value, fading out at the second.
float2 SsrThickness(float scene_depth, float start_depth) {
  const float travel = max(1.f, abs(scene_depth - start_depth));
  return float2(0.15f + 0.04f * travel, 0.45f + 0.08f * travel);
}


[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
  uint2 size;
  traced.GetDimensions(size.x, size.y);
  if (any(id.xy >= size)) return;
  traced[id.xy] = 0.f;
  blur[id.xy] = 0.f;

  const float3 position = view_position.Load(int3(id.xy, 0)).xyz;
  if (!GiIsSurface(position)) return;
  uint2 previous_size;
  previous_position.GetDimensions(previous_size.x, previous_size.y);
  const bool has_previous = all(previous_size == size);

  // Debug View "Reprojection": the check for the surface itself, every pixel. Green: last frame saw
  // the same surface there, red: another one (disocclusion, or wrong previous matrices if whole
  // areas turn red while the camera moves), blue: no last frame.
  if (CUSTOM_SSR_DEBUG >= 2.f) {
    float3 check = float3(0.f, 0.f, 0.3f);
    const float3 expected = GiViewToPrevView(position);
    const float4 clip = GiTransform(GI_PROJECTION_PREV, expected);
    if (has_previous && clip.w > 0.f) {
      const float2 pixel = GiClipToPixel(clip);
      check = (all(pixel >= 0.f) && all(pixel < float2(size)))
                  ? lerp(float3(0.f, 0.3f, 0.f), float3(1.f, 0.f, 0.f),
                         saturate(SsrReprojectionError(previous_position.Load(int3(int2(pixel), 0)).xyz, expected) - 0.5f))
                  : float3(0.3f, 0.3f, 0.f);  // off screen last frame
    }
    traced[id.xy] = float4(check, 1.f);
    return;
  }
  const float4 material = gbuffer1.Load(int3(id.xy, 0));
  const float roughness = SsrRoughness(material);
  if (roughness >= CUSTOM_SSR_MAX_ROUGHNESS) return;
  // The game's own SSR (0x9BDF8B36) reflects with G-buffer 4's normal where G-buffer 4 holds no
  // emissive (.w <= 0) and G-buffer 1 no specular color (.x < 1): there it is a second, smoother
  // normal (the composite lights with G-buffer 0's, wood grain and all).
  const float4 gbuffer4_value = gbuffer4.Load(int3(id.xy, 0));
  const bool reflection_normal = gbuffer4_value.w <= 0.f && material.x < 1.f
                                 && dot(gbuffer4_value.xyz, gbuffer4_value.xyz) > 0.01f  // not cleared
                                 && any(abs(gbuffer4_value.xyz - 0.5f) > 0.01f);         // not a zero normal
  const float3 normal = GiViewNormal(reflection_normal ? gbuffer4_value : gbuffer.Load(int3(id.xy, 0)));
  const float3 view = normalize(-position);
  const float n_dot_v = dot(normal, view);
  if (n_dot_v <= 0.f) return;
  const float3 direction = reflect(-view, normal);
  // Without a hit: a small blur by roughness bridges isolated misses on rough surfaces (mirrors
  // stay at 0, misses don't smear across their edges).
  blur[id.xy] = min(roughness * roughness * 12.f, 2.f);

  // Start slightly off the surface (grazing self hits), end in front of the camera (clip w > 0);
  // both ends projected to pixels.
  const float3 origin = position + normal * (0.02f + length(position) * 0.002f);
  const float4 clip_start = GiTransform(GI_PROJECTION, origin);
  const float min_w = 0.05f;
  if (clip_start.w <= min_w) return;  // at the near plane (camera in a wall): the clip below would invert
  float ray_length = SSR_MAX_LENGTH;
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
  const uint max_iterations = (CUSTOM_SSR_QUALITY >= 2.f) ? 160u : ((CUSTOM_SSR_QUALITY >= 1.f) ? 96u : 48u);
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
      && SsrReprojectionError(previous_position.Load(int3(int2(pixel_previous), 0)).xyz, GiViewToPrevView(hit)) > 1.f) {
    return;
  }
  const float3 encoded = max(radiance.Load(int3(int2(pixel_previous), 0)).rgb, 0.f) / max(gi_common[3].x, 1e-4f);
  const float3 color = min(encoded * encoded, 64.f);  // linear; capped against single glints

  // Confidence: the soft end of the thickness, faded towards the screen edges (no information
  // behind them), towards the ray's maximum length and near the roughness limit.
  const float ray_distance = length(hit - position);
  const float hit_depth = SsrDepth(hit);
  const float2 thickness = SsrThickness(hit_depth, start_depth);
  float confidence = saturate((thickness.y - (1.f / (start_k + delta_k * hit_s) - hit_depth)) / (thickness.y - thickness.x));
  const float2 uv = (float2(hit_pixel) + 0.5f) / float2(size);
  const float2 edge = min(uv, 1.f - uv);
  confidence *= saturate(min(edge.x, edge.y) / 0.05f);
  confidence *= saturate((SSR_MAX_LENGTH - ray_distance) / (SSR_MAX_LENGTH * 0.15f));
  confidence *= saturate((CUSTOM_SSR_MAX_ROUGHNESS - roughness) / max(CUSTOM_SSR_MAX_ROUGHNESS * 0.25f, 1e-3f));
  traced[id.xy] = float4(color * confidence, confidence);

  // Blur: the reflection lobe (GGX alpha = roughness^2), narrower at grazing angles (an isotropic
  // pyramid can't stretch it vertically, so it errs on sharp), seen from the camera at the virtual
  // image's distance (camera to surface plus surface to hit): a mirror stays sharp, contact
  // reflections sharpen towards the contact.
  const float cone = 0.15f * roughness * roughness * lerp(0.25f, 1.f, saturate(n_dot_v));
  // Pixels per unit of view y / distance: projection scale over the viewport's clip per pixel.
  const float focal_pixels = abs(gi_camera[GI_PROJECTION + 1u].y / gi_common[1].y);
  const float footprint = ray_distance / max(length(position) + ray_distance, 0.1f) * cone * focal_pixels;
  blur[id.xy] = clamp(log2(1.f + footprint), 0.f, float(SSR_MIPS - 1u));
}
