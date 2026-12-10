// Screen space reflections, trace (full res). Per pixel one ray in the mirror direction, marched
// across the screen (perspective correct between its projected ends) against the game's view
// positions; each crossing behind a surface is refined by bisection. A hit takes the previous frame's scene color at the hit
// surface (reprojected, scene_color.hpp). Output:
//   traced (mip 0 of the pyramid): rgb = color * confidence, a = confidence (premultiplied, so the
//     downsampled mips average the hits and their coverage),
//   blur: the pyramid level the composite reads here, the footprint of the cone of the surface's
//     roughness at the hit distance (the composite's cubemap blur in screen pixels).
// Rougher surfaces than CUSTOM_SSR_MAX_ROUGHNESS, sky and misses write 0: the cubemap stays.
#include "./ssr_common.hlsli"

Texture2D<float4> view_position : register(t0);  // the game's g_SamplerViewPosition
Texture2D<float4> gbuffer : register(t1);        // the game's G-buffer 0: world normal + 0.5
Texture2D<float4> gbuffer1 : register(t2);       // the game's G-buffer 1: .y roughness, .w wetness
Texture2D<float4> radiance : register(t3);       // previous frame's scene color (sqrt encoded)
RWTexture2D<float4> traced : register(u0);
RWTexture2D<float> blur : register(u1);

static const float SSR_MAX_LENGTH = 200.f;   // meters along the ray
static const uint SSR_REFINE_STEPS = 6u;

// Interleaved gradient noise: start offset of the steps (fixed per pixel, no flicker).
float SsrNoise(uint2 pixel) {
  return frac(52.9829189f * frac(dot(float2(pixel), float2(0.06711056f, 0.00583715f))));
}

// Scene behind the ray point: hit when the ray is farther from the camera than the surface seen in
// its pixel, but not by more than the surface's assumed thickness (else it passed behind it).
// Distances along the pixel's line of sight, independent of the view space axes.
int SsrTest(float3 ray, float3 scene) {
  if (!GiIsSurface(scene)) return 0;  // sky: never a hit
  const float scene_distance = length(scene);
  const float behind = length(ray) - scene_distance;
  if (behind <= 0.f) return 0;
  return behind < max(0.25f, scene_distance * 0.03f) ? 1 : -1;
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
  const float roughness = SsrRoughness(gbuffer1.Load(int3(id.xy, 0)));
  if (roughness >= CUSTOM_SSR_MAX_ROUGHNESS) return;
  const float3 normal = GiViewNormal(gbuffer.Load(int3(id.xy, 0)));
  const float3 view = normalize(-position);
  if (dot(normal, view) <= 0.f) return;
  const float3 direction = reflect(-view, normal);

  // Ray end in front of the camera (clip w > 0), its ends projected to pixels.
  const float4 clip_start = GiTransform(GI_PROJECTION, position);
  float ray_length = SSR_MAX_LENGTH;
  float4 clip_end = GiTransform(GI_PROJECTION, position + direction * ray_length);
  const float min_w = 0.05f;
  if (clip_end.w < min_w) {
    ray_length *= (clip_start.w - min_w) / (clip_start.w - clip_end.w);
    clip_end = GiTransform(GI_PROJECTION, position + direction * ray_length);
  }
  const float3 end = position + direction * ray_length;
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
  // The first 1.5 pixels are skipped: there the ray still sees its own surface.
  const float first_s = 1.5f / max(length(pixel_delta), 1e-3f);
  if (first_s >= on_screen) return;

  // Perspective correct: view position / w and 1 / w are linear across the screen.
  const float start_k = 1.f / clip_start.w;
  const float end_k = 1.f / clip_end.w;
  const float3 start_q = position * start_k;
  const float3 end_q = end * end_k;

  // Steps denser near the start (squared spacing): close reflections need the detail, far hits are
  // found by the crossing test below even with long steps.
  const float jitter = SsrNoise(id.xy);
  float front_s = first_s;
  bool was_front = true;
  float hit_s = -1.f;
  [loop]
  for (uint i = 0u; i < steps; ++i) {
    const float t = (float(i) + jitter) / float(steps);
    const float s = lerp(first_s, on_screen, t * t);
    const int2 pixel = int2(pixel_start + pixel_delta * s);
    const float3 ray = lerp(start_q, end_q, s) / lerp(start_k, end_k, s);
    const int test = SsrTest(ray, view_position.Load(int3(pixel, 0)).xyz);
    if (test == 0) {
      front_s = s;
      was_front = true;
      continue;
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
        const int2 mid_pixel = int2(pixel_start + pixel_delta * mid_s);
        const float3 mid_ray = lerp(start_q, end_q, mid_s) / lerp(start_k, end_k, mid_s);
        if (SsrTest(mid_ray, view_position.Load(int3(mid_pixel, 0)).xyz) != 0) {
          far_s = mid_s;
        } else {
          near_s = mid_s;
        }
      }
      const int2 far_pixel = int2(pixel_start + pixel_delta * far_s);
      const float3 far_ray = lerp(start_q, end_q, far_s) / lerp(start_k, end_k, far_s);
      [branch] if (SsrTest(far_ray, view_position.Load(int3(far_pixel, 0)).xyz) > 0) {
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
  if (dot(GiViewNormal(gbuffer.Load(int3(hit_pixel, 0))), direction) > 0.2f) return;

  // Previous frame's color at the hit surface.
  const float4 clip_previous = GiTransform(GI_PROJECTION_PREV, GiViewToPrevView(hit));
  if (clip_previous.w <= 0.f) return;
  const float2 pixel_previous = GiClipToPixel(clip_previous);
  if (any(pixel_previous < 0.f) || any(pixel_previous >= float2(size))) return;
  const float3 encoded = max(radiance.Load(int3(int2(pixel_previous), 0)).rgb, 0.f) / max(gi_common[3].x, 1e-4f);
  const float3 color = min(encoded * encoded, 64.f);  // linear; capped against single glints

  // Confidence: faded towards the screen edges (no information behind them), at the end of the
  // ray and near the roughness limit.
  const float2 uv = (float2(hit_pixel) + 0.5f) / float2(size);
  const float2 edge = min(uv, 1.f - uv);
  float confidence = saturate(min(edge.x, edge.y) / 0.08f);
  confidence *= saturate((1.f - hit_s) / 0.15f);
  confidence *= saturate((CUSTOM_SSR_MAX_ROUGHNESS - roughness) / max(CUSTOM_SSR_MAX_ROUGHNESS * 0.25f, 1e-3f));
  traced[id.xy] = float4(color * confidence, confidence);

  // Blur: the composite's cubemap mip for this roughness, (1 - (1 - r)^2) * 6, on a cubemap of
  // about 128 texels per 90 degree face: a cone of about 0.0123 rad * 2^mip. Its width at the hit
  // distance, in pixels at the hit's distance from the camera.
  const float gloss = 1.f - roughness;
  const float cone = 0.0123f * exp2((1.f - gloss * gloss) * 6.f);
  // Pixels per unit of view y / distance: projection scale over the viewport's clip per pixel.
  const float focal_pixels = abs(gi_camera[GI_PROJECTION + 1u].y / gi_common[1].y);
  const float footprint = length(hit - position) * cone / max(length(hit), 0.1f) * focal_pixels;
  blur[id.xy] = clamp(log2(max(footprint, 1.f)), 0.f, float(SSR_MIPS - 1u));
}
