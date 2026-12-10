// Screen space reflections, trace (full res). Per pixel one ray in the mirror direction, marched
// across the screen (perspective correct between its projected ends) against the game's view
// positions; each crossing behind a surface is refined by bisection. A hit takes the previous
// frame's scene color at the hit surface (reprojected, scene_color.hpp). Output:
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
RWTexture2D<float4> traced : register(u0);
RWTexture2D<float> blur : register(u1);

static const float SSR_MAX_LENGTH = 200.f;   // meters along the ray
static const uint SSR_REFINE_STEPS = 6u;

// Interleaved gradient noise: start offset of the steps (fixed per pixel, no flicker).
float SsrNoise(uint2 pixel) {
  return frac(52.9829189f * frac(dot(float2(pixel), float2(0.06711056f, 0.00583715f))));
}

float SsrDepth(float3 view_position) {
  return dot(gi_camera[GI_PROJECTION + 3u], float4(view_position, 1.f));
}

// Surface thickness behind the depth seen in a pixel, growing with the distance the ray travelled
// (as the game's trace 0xD6B8B50C): full up to the first value, fading out at the second.
float2 SsrThickness(float scene_depth, float start_depth) {
  const float travel = max(1.f, abs(scene_depth - start_depth));
  return float2(0.15f + 0.04f * travel, 0.45f + 0.08f * travel);
}

// Ray point against the scene in its pixel: 0 in front of it (or sky), 1 behind it within its
// thickness (a hit), -1 farther behind (passed behind the object).
int SsrTest(float ray_depth, float3 scene, float start_depth) {
  if (!GiIsSurface(scene)) return 0;
  const float scene_depth = SsrDepth(scene);
  const float behind = ray_depth - scene_depth;
  if (behind <= 0.f) return 0;
  return behind < SsrThickness(scene_depth, start_depth).y ? 1 : -1;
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

  // Part of the segment on screen (the start is on screen).
  float on_screen = 1.f;
  [unroll]
  for (uint axis = 0u; axis < 2u; ++axis) {
    if (pixel_delta[axis] > 0.f) on_screen = min(on_screen, (float(size[axis]) - 0.5f - pixel_start[axis]) / pixel_delta[axis]);
    if (pixel_delta[axis] < 0.f) on_screen = min(on_screen, (0.5f - pixel_start[axis]) / pixel_delta[axis]);
  }
  on_screen = max(on_screen, 0.f);
  const uint steps = (CUSTOM_SSR_QUALITY >= 2.f) ? 64u : ((CUSTOM_SSR_QUALITY >= 1.f) ? 32u : 16u);
  // The first 2 pixels are skipped: there the ray still sees its own surface.
  const float first_s = 2.f / max(length(pixel_delta), 1e-3f);
  if (first_s >= on_screen) return;

  // Perspective correct: 1 / w is linear across the screen, w is the ray's depth.
  const float start_k = 1.f / clip_start.w;
  const float end_k = 1.f / clip_end.w;
  const float start_depth = clip_start.w;

  // Steps a little denser near the start (t^1.5; screen space is already compressed with depth).
  const float jitter = SsrNoise(id.xy);
  float front_s = first_s;
  bool was_front = true;
  float hit_s = -1.f;
  [loop]
  for (uint i = 0u; i < steps; ++i) {
    const float t = (float(i) + jitter) / float(steps);
    const float s = lerp(first_s, on_screen, t * sqrt(t));
    const int test = SsrTest(1.f / lerp(start_k, end_k, s), view_position.Load(int3(int2(pixel_start + pixel_delta * s), 0)).xyz, start_depth);
    if (test == 0) {
      front_s = s;
      was_front = true;
      continue;
    }
    if (test > 0 && !was_front) {
      // Came out behind an object straight into a hit: nothing in front to bisect against.
      hit_s = s;
      break;
    }
    // The ray went behind a surface since the last step in front: bisect the crossing (behind
    // counts as the far side), then accept it if the ray is within the surface's thickness there.
    // At grazing angles one step can overshoot a hit by more than the thickness, which a plain
    // per step test would take for passing behind an object.
    [branch] if (was_front) {
      float near_s = front_s;
      float far_s = s;
      [loop]
      for (uint j = 0u; j < SSR_REFINE_STEPS; ++j) {
        const float mid_s = 0.5f * (near_s + far_s);
        if (SsrTest(1.f / lerp(start_k, end_k, mid_s), view_position.Load(int3(int2(pixel_start + pixel_delta * mid_s), 0)).xyz, start_depth) != 0) {
          far_s = mid_s;
        } else {
          near_s = mid_s;
        }
      }
      [branch] if (SsrTest(1.f / lerp(start_k, end_k, far_s), view_position.Load(int3(int2(pixel_start + pixel_delta * far_s), 0)).xyz, start_depth) > 0) {
        hit_s = far_s;
        break;
      }
    }
    was_front = false;  // behind a thin object: march on until in front again
  }
  if (hit_s < 0.f) return;

  const int2 hit_pixel = int2(pixel_start + pixel_delta * hit_s);
  const float3 hit = view_position.Load(int3(hit_pixel, 0)).xyz;
  // Back faces (the ray entered a surface from behind): no hit.
  if (dot(GiViewNormal(gbuffer.Load(int3(hit_pixel, 0))), direction) > 0.05f) return;

  // Previous frame's color at the hit surface.
  const float4 clip_previous = GiTransform(GI_PROJECTION_PREV, GiViewToPrevView(hit));
  if (clip_previous.w <= 0.f) return;
  const float2 pixel_previous = GiClipToPixel(clip_previous);
  if (any(pixel_previous < 0.f) || any(pixel_previous >= float2(size))) return;
  const float3 encoded = max(radiance.Load(int3(int2(pixel_previous), 0)).rgb, 0.f) / max(gi_common[3].x, 1e-4f);
  const float3 color = min(encoded * encoded, 64.f);  // linear; capped against single glints

  // Confidence: the soft end of the thickness, faded towards the screen edges (no information
  // behind them), towards the ray's maximum length and near the roughness limit.
  const float ray_distance = length(hit - position);
  const float hit_depth = SsrDepth(hit);
  const float2 thickness = SsrThickness(hit_depth, start_depth);
  float confidence = saturate((thickness.y - (1.f / lerp(start_k, end_k, hit_s) - hit_depth)) / (thickness.y - thickness.x));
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
