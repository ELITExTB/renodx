// Screen space reflections, spatial resolve (full res, stage 2b): each pixel's reflection from the
// half res rays of its 3x3 half res neighborhood (ssr_trace), as in AMD FidelityFX SSSR's resolve
// (idea only, own implementation):
//   - a neighbor's hit seen from this pixel (parallax: direction to the neighbor's hit point),
//     weighted by the pdf this pixel's GGX lobe gives that direction over the neighbor's sampling
//     pdf (ratio estimator; 1 for an unchanged direction, capped at SSR_MAX_PDF_RATIO: a tail
//     sample whose hit lies near this pixel's lobe center would otherwise outweigh the others
//     many times and stand out as a bright colored dot),
//     near mirrors by the distance to the traced pixel instead (a mirror takes its own ray),
//   - bilateral: same plane (distance along this pixel's normal), similar normal and roughness, so
//     a stair's tread and riser don't mix,
//   - colors averaged compressed (c / (1 + max channel), SsrCompress) and expanded after: one bright 1 px hit next to
//     dark ones no longer flickers in, an evenly bright area keeps its value,
//   - misses count for the confidence (sparse hits stay transparent), not for the color.
// Only tiles marked by ssr_hiz_build are resolved; half res rays of unmarked tiles aren't read
// (not traced there; their pixels had no surface and gave no ray).
// Outputs: resolved = premultiplied color (rgb * confidence, confidence); resolved_surface = this
// pixel's reflection normal (octahedral), roughness (-1: no reflection) and the hits' mean distance
// from it (0: none), both read by ssr_temporal.
// Debug views: 2 Reprojection (the check of the surface itself against last frame's view
// positions), 3 Raw Trace (the half res rays unresolved); ssr_temporal passes them through.
#include "./ssr_common.hlsli"

Texture2D<float4> view_position : register(t0);  // the game's g_SamplerViewPosition
Texture2D<float4> traced_color : register(t1);   // ssr_trace (half res)
Texture2D<float4> traced_ray : register(t2);
Texture2D<float4> traced_surface : register(t3);
Texture2D<float4> previous_position : register(t4);  // last frame's view positions, unbound without
Texture2D<float4> gbuffer : register(t5);
Texture2D<float4> gbuffer1 : register(t6);
Texture2D<float4> gbuffer4 : register(t7);
Texture2D<uint> tiles : register(t8);  // ssr_hiz_build's tile marks, 8x8 pixels per texel
RWTexture2D<float4> resolved : register(u0);
RWTexture2D<float4> resolved_surface : register(u1);

static const float SSR_GLOSSY_ROUGHNESS = 0.08f;  // smoother: weighted by distance to the traced pixel
static const float SSR_MAX_PDF_RATIO = 2.f;

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
  uint2 size;
  resolved.GetDimensions(size.x, size.y);
  if (any(id.xy >= size)) return;
  if (tiles.Load(int3(id.xy >> 3u, 0)) == 0u) return;
  // Each output is written once (no clear first: these are full res float4 targets).
  uint2 half_size;
  traced_color.GetDimensions(half_size.x, half_size.y);

  // Debug views Reprojection and Raw Trace: no reflection surface for the temporal pass.
  if (CUSTOM_SSR_DEBUG >= 1.5f && CUSTOM_SSR_DEBUG < 3.5f) resolved_surface[id.xy] = float4(0.f, 0.f, -1.f, 0.f);
  // Debug View "Reprojection": whether last frame saw the same surface at this pixel. Green: yes,
  // red: another one (disocclusion; whole areas would mean wrong previous matrices), yellow: off
  // screen last frame, blue: no last frame.
  if (CUSTOM_SSR_DEBUG >= 1.5f && CUSTOM_SSR_DEBUG < 2.5f) {
    const float3 position = view_position.Load(int3(id.xy, 0)).xyz;
    if (!GiIsSurface(position)) {
      resolved[id.xy] = 0.f;
      return;
    }
    uint2 previous_size;
    previous_position.GetDimensions(previous_size.x, previous_size.y);
    float3 check = float3(0.f, 0.f, 0.3f);
    const float3 expected = GiViewToPrevView(position);
    const float4 clip = GiTransform(GI_PROJECTION_PREV, expected);
    if (all(previous_size == size) && clip.w > 0.f) {
      const float2 pixel = GiClipToPixel(clip);
      check = (all(pixel >= 0.f) && all(pixel < float2(size)))
                  ? lerp(float3(0.f, 0.3f, 0.f), float3(1.f, 0.f, 0.f),
                         saturate(GiReprojectionError(previous_position.Load(int3(int2(pixel), 0)).xyz, expected) - 0.5f))
                  : float3(0.3f, 0.3f, 0.f);
    }
    resolved[id.xy] = float4(check, 1.f);
    return;
  }
  // Debug View "Raw Trace": the half res rays as traced, nearest texel.
  if (CUSTOM_SSR_DEBUG >= 2.5f && CUSTOM_SSR_DEBUG < 3.5f) {
    resolved[id.xy] = traced_color.Load(int3(min(id.xy >> 1u, half_size - 1u), 0));
    return;
  }

  SsrSurface surface;
  if (!SsrLoadSurface(view_position, gbuffer, gbuffer1, gbuffer4, int2(id.xy), surface)) {
    resolved[id.xy] = 0.f;
    resolved_surface[id.xy] = float4(0.f, 0.f, -1.f, 0.f);
    return;
  }
  const float3 view = normalize(-surface.position);
  const float alpha = max(surface.roughness * surface.roughness, 0.0025f);
  const float n_dot_v = dot(surface.normal, view);
  const bool glossy = surface.roughness >= SSR_GLOSSY_ROUGHNESS;
  const float plane_tolerance = 0.02f + 0.01f * SsrDepth(surface.position);

  float3 color_sum = 0.f;
  float color_weight = 0.f;
  float confidence_sum = 0.f;
  float weight_sum = 0.f;
  float distance_sum = 0.f;
  const int2 center = int2(id.xy >> 1u);
  [unroll]
  for (int dy = -1; dy <= 1; ++dy) {
    [unroll]
    for (int dx = -1; dx <= 1; ++dx) {
      const int2 texel = center + int2(dx, dy);
      if (any(texel < 0) || any(texel >= int2(half_size))) continue;
      const uint2 neighbor_pixel = SsrTracedPixel(uint2(texel), size);
      if (tiles.Load(int3(neighbor_pixel >> 3u, 0)) == 0u) continue;  // not traced (no ray there)
      const float4 ray = traced_ray.Load(int3(texel, 0));
      if (ray.z < 0.f) continue;  // no ray (no surface, too rough, below the surface)
      const float4 neighbor = traced_surface.Load(int3(texel, 0));
      if (neighbor.w <= 0.f) continue;
      const float3 neighbor_position = view_position.Load(int3(neighbor_pixel, 0)).xyz;

      // Bilateral: the same plane, a similar normal and roughness.
      const float plane_error = abs(dot(neighbor_position - surface.position, surface.normal)) / plane_tolerance;
      if (plane_error >= 2.5f) continue;
      float weight = exp2(-plane_error * plane_error);
      const float normal_weight = saturate((dot(surface.normal, SsrOctDecode(neighbor.xy)) - 0.85f) / 0.15f);
      weight *= normal_weight * normal_weight;
      weight *= saturate(1.f - abs(neighbor.z - surface.roughness) / 0.15f);
      if (weight <= 0.f) continue;

      // The neighbor's ray seen from here: towards its hit point (parallax), a miss along its direction.
      float3 direction = SsrOctDecode(ray.xy);
      float hit_length = 0.f;
      if (ray.z > 0.f) {
        const float3 to_hit = neighbor_position + direction * ray.z - surface.position;
        hit_length = length(to_hit);
        direction = to_hit / max(hit_length, 1e-4f);
        if (dot(direction, surface.normal) <= 0.f) continue;
      }
      const float2 offset = float2(neighbor_pixel) - float2(id.xy);
      if (glossy) {
        // This pixel's lobe over the neighbor's sampling pdf (a mirror ray of a smoother neighbor
        // has no pdf: a small fixed weight), and a soft falloff with the distance to the traced
        // pixel: without it the four pixels of a 2x2 block read the same neighbors with the same
        // weights and the half res grid stays visible as blocks, even averaged over frames.
        weight *= ray.w > 0.f
                      ? min(SsrVndfPdf(n_dot_v, dot(surface.normal, normalize(view + direction)), alpha) / ray.w,
                            SSR_MAX_PDF_RATIO)
                      : 0.5f;
        weight *= exp2(-dot(offset, offset) / 8.f);
      } else {
        // Near mirror: the traced pixel's own ray dominates, the others fill in by distance.
        weight *= exp2(-dot(offset, offset));
      }

      weight_sum += weight;
      const float4 hit = traced_color.Load(int3(texel, 0));
      if (hit.a > 1e-4f) {
        const float3 hit_color = hit.rgb / hit.a;
        const float hit_weight = weight * hit.a;
        color_sum += hit_weight * SsrCompress(hit_color);
        color_weight += hit_weight;
        confidence_sum += hit_weight;
        distance_sum += hit_weight * hit_length;
      }
    }
  }
  const bool hits = weight_sum > 1e-5f && color_weight > 1e-5f;
  resolved_surface[id.xy] = float4(SsrOctEncode(surface.normal), surface.roughness, hits ? distance_sum / color_weight : 0.f);
  const float confidence = hits ? saturate(confidence_sum / weight_sum) : 0.f;
  resolved[id.xy] = hits ? float4(SsrExpand(color_sum / color_weight) * confidence, confidence) : 0.f;
}
