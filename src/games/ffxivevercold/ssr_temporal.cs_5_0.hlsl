// Screen space reflections, temporal accumulation (full res, stage 2c). Averages ssr_resolve's
// result over frames (up to SSR_HISTORY_ROUGH frames on rough surfaces, SSR_HISTORY_MIRROR on near
// mirrors, which have little noise and must follow motion), so the single rays per 2x2 pixels and
// the bright single hits on rough floors settle into the smooth reflection they average to.
// Last frame's result is found two ways:
//   - surface: where this surface was last frame (right for rough reflections, which stick to the
//     surface),
//   - virtual image: where the reflected point, seen behind the mirror at the hits' mean distance
//     (position * (1 + hit distance / |position|)), was last frame (right for mirror reflections,
//     which move against the surface when the camera moves),
// blended by roughness (virtual on mirrors, surface from roughness 0.5 on), each alone if the other
// fails. Fetched bilinearly by hand: a tap only counts if last frame's view position there is this
// surface (surface: GiReprojectionError, virtual: on this surface's plane), so no other surface
// leaks in at edges (no sampler needed). The history is clamped to the current frame's neighborhood
// (mean +- k standard deviations of 3x3 taps 4 pixels apart, which see separate half res rays; k
// wide while the history holds still, narrow when it moved 1.5 pixels or more), all averaging in
// compressed colors (SsrCompress). With a still camera and a settled history the current frame may
// only differ from it by a bounded step (single bright hits don't flash in). No history
// (disocclusion, first frame): the current frame alone, the count starts over.
// Only tiles marked by ssr_hiz_build are written (the neighborhood skips unmarked ones too: not
// resolved there); a history texel in a tile last frame didn't mark
// counts as no reflection (0, count 0), which it was before the tiles skipped it.
// Output: premultiplied color (rgb * confidence, confidence), read by the composite at t21, and the
// frame count per pixel; both are next frame's history (ssr.hpp swaps two pairs).
// Debug views: 2 Reprojection, 3 Raw Trace, 4 Resolved pass ssr_resolve's result through, 5 History
// shows the reprojection used (red none, green surface, blue virtual image).
#include "./ssr_common.hlsli"

Texture2D<float4> view_position : register(t0);     // the game's g_SamplerViewPosition
Texture2D<float4> resolved : register(t1);          // ssr_resolve
Texture2D<float4> resolved_surface : register(t2);  // normal (octahedral), roughness (-1 none), hit distance
Texture2D<float4> history : register(t3);           // last frame's output, unbound without
Texture2D<float> history_count : register(t4);
Texture2D<float4> previous_position : register(t5);  // last frame's view positions, unbound without
Texture2D<uint> tiles : register(t6);                // this frame's tile marks (ssr_hiz_build)
Texture2D<uint> previous_tiles : register(t7);       // last frame's, for the history
RWTexture2D<float4> output : register(u0);
RWTexture2D<float> output_count : register(u1);

static const float SSR_HISTORY_ROUGH = 24.f;
static const float SSR_HISTORY_MIRROR = 4.f;

// Last frame's output around a pixel center (GiClipToPixel), compressed. Taps that saw another
// surface last frame are dropped and the rest renormalized; false if too little is left.
bool SsrFetchHistory(float2 pixel_center, int2 size, float3 expected, float3 previous_normal,
                     float plane_tolerance, bool virtual_image, out float4 value, out float count) {
  value = 0.f;
  count = 0.f;
  const float2 p = pixel_center - 0.5f;
  const int2 base = int2(floor(p));
  const float2 f = p - float2(base);
  float weight_sum = 0.f;
  [unroll]
  for (int i = 0; i < 4; ++i) {
    const int2 offset = int2(i & 1, i >> 1);
    const int2 tap = base + offset;
    if (any(tap < 0) || any(tap >= size)) continue;
    const float weight = (offset.x != 0 ? f.x : 1.f - f.x) * (offset.y != 0 ? f.y : 1.f - f.y);
    if (weight <= 0.f) continue;
    const float3 previous = previous_position.Load(int3(tap, 0)).xyz;
    const bool same = virtual_image
                          ? GiIsSurface(previous) && abs(dot(previous - expected, previous_normal)) < plane_tolerance
                          : GiReprojectionError(previous, expected) < 1.f;
    if (!same) continue;
    const bool marked = previous_tiles.Load(int3(tap >> 3, 0)) != 0u;
    const float4 texel = marked ? history.Load(int3(tap, 0)) : 0.f;
    value += weight * float4(SsrCompress(texel.rgb), texel.a);
    count += weight * (marked ? history_count.Load(int3(tap, 0)) : 0.f);
    weight_sum += weight;
  }
  if (weight_sum < 0.05f) return false;
  value /= weight_sum;
  count /= weight_sum;
  return true;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
  uint2 size;
  output.GetDimensions(size.x, size.y);
  if (any(id.xy >= size)) return;
  if (tiles.Load(int3(id.xy >> 3u, 0)) == 0u) return;

  // Each output is written once: here where the current frame passes through as is, else at the end.
  const float4 current = resolved.Load(int3(id.xy, 0));
  const float4 surface = resolved_surface.Load(int3(id.xy, 0));
  // Reprojection, Raw Trace, Resolved: ssr_resolve's output as is (the history starts over after);
  // no reflection here.
  if ((CUSTOM_SSR_DEBUG >= 1.5f && CUSTOM_SSR_DEBUG < 4.5f) || surface.z < 0.f) {
    output[id.xy] = current;
    output_count[id.xy] = 0.f;
    return;
  }
  const float3 position = view_position.Load(int3(id.xy, 0)).xyz;
  const float3 normal = SsrOctDecode(surface.xy);
  const float roughness = surface.z;
  const float hit_distance = surface.w;

  // Current frame's neighborhood (compressed), for the clamp. Taps 4 pixels apart: the resolve
  // spreads each half res ray over about 6x6 pixels, closer taps see the same rays and the window
  // shrinks around this frame's noise (the history then follows the noise instead of averaging it).
  // Taps without a reflection (sky, too rough) are skipped: their 0 pulled the mean down and the
  // deviation up at edges. The center always counts.
  const float4 now = float4(SsrCompress(current.rgb), current.a);
  float4 sum = now;
  float4 sum_squared = now * now;
  float taps = 1.f;
  [unroll]
  for (int y = -1; y <= 1; ++y) {
    [unroll]
    for (int x = -1; x <= 1; ++x) {
      if (x == 0 && y == 0) continue;
      const int2 tap = clamp(int2(id.xy) + 4 * int2(x, y), 0, int2(size) - 1);
      if (tiles.Load(int3(tap >> 3, 0)) == 0u || resolved_surface.Load(int3(tap, 0)).z < 0.f) continue;
      const float4 texel = resolved.Load(int3(tap, 0));
      const float4 value = float4(SsrCompress(texel.rgb), texel.a);
      sum += value;
      sum_squared += value * value;
      taps += 1.f;
    }
  }
  const float4 mean = sum / taps;
  const float4 sigma = sqrt(max(sum_squared / taps - mean * mean, 0.f));

  // Rough reflections are noisier: a wider clamp window and more frames.
  const float rough = saturate(roughness / 0.3f);
  const float max_count = lerp(SSR_HISTORY_MIRROR, SSR_HISTORY_ROUGH, rough);

  bool has_history = false;
  float virtual_amount = 0.f;
  float4 previous = 0.f;
  float count = 0.f;
  float motion = 0.f;  // pixels the history moved since last frame
  uint2 history_size;
  history.GetDimensions(history_size.x, history_size.y);
  uint2 previous_size;
  previous_position.GetDimensions(previous_size.x, previous_size.y);
  if (all(history_size == size) && all(previous_size == size)) {
    const float3 expected = GiViewToPrevView(position);
    const float3 previous_normal = normalize(GiViewToPrevView(position + normal) - expected);
    const float plane_tolerance = 0.02f + 0.01f * SsrDepth(position);

    float4 surface_value = 0.f;
    float surface_count = 0.f;
    bool surface_found = false;
    float surface_motion = 0.f;
    const float4 clip = GiTransform(GI_PROJECTION_PREV, expected);
    if (clip.w > 0.f) {
      const float2 pixel = GiClipToPixel(clip);
      surface_motion = length(pixel - (float2(id.xy) + 0.5f));
      surface_found = SsrFetchHistory(pixel, int2(size), expected, previous_normal, plane_tolerance, false,
                                      surface_value, surface_count);
    }
    float4 virtual_value = 0.f;
    float virtual_count = 0.f;
    bool virtual_found = false;
    float virtual_motion = 0.f;
    // The virtual image only counts below roughness 0.5 or without the surface's history (the blend
    // below), so it isn't fetched otherwise.
    if (hit_distance > 0.f && (roughness < 0.5f || !surface_found)) {
      const float3 virtual_point = position * (1.f + hit_distance / max(length(position), 1e-4f));
      const float4 virtual_clip = GiTransform(GI_PROJECTION_PREV, GiViewToPrevView(virtual_point));
      if (virtual_clip.w > 0.f) {
        const float2 pixel = GiClipToPixel(virtual_clip);
        virtual_motion = length(pixel - (float2(id.xy) + 0.5f));
        virtual_found = SsrFetchHistory(pixel, int2(size), expected, previous_normal, 2.f * plane_tolerance, true,
                                        virtual_value, virtual_count);
      }
    }
    if (surface_found || virtual_found) {
      has_history = true;
      virtual_amount = virtual_found ? (surface_found ? saturate(1.f - 2.f * roughness) : 1.f) : 0.f;
      previous = lerp(surface_value, virtual_value, virtual_amount);
      count = lerp(surface_count, virtual_count, virtual_amount);
      motion = lerp(surface_motion, virtual_motion, virtual_amount);
    }
  }

  if (CUSTOM_SSR_DEBUG >= 4.5f) {
    // History: count 0 keeps the real history out while the colors below are written.
    output[id.xy] = float4(has_history ? float3(0.f, 1.f - virtual_amount, virtual_amount) * 0.5f : float3(0.6f, 0.f, 0.f), 1.f);
    output_count[id.xy] = 0.f;
    return;
  }

  float4 result = now;
  count = has_history ? min(count + 1.f, max_count) : 1.f;
  if (has_history) {
    // Window in standard deviations: wide while the camera holds still (the noise averages out,
    // only large changes such as a reflected character walking by are cut), narrow in motion.
    const float window = lerp(lerp(3.f, 5.f, rough), lerp(1.25f, 2.5f, rough), saturate(motion / 1.5f));
    previous = clamp(previous, mean - window * sigma, mean + window * sigma);
    // Still camera and a settled history (rough surfaces only, mirrors stop at 4 frames): this
    // frame may differ from it by at most 0.35 (compressed), so a single frame's rare bright hit
    // doesn't flash in. A light switching on still gets through within a few frames. (Melchior)
    const float4 limited = (motion < 0.5f && count >= 7.f) ? clamp(now, previous - 0.35f, previous + 0.35f) : now;
    result = lerp(previous, limited, 1.f / count);
  }
  output[id.xy] = float4(SsrExpand(result.rgb), saturate(result.a));
  output_count[id.xy] = count;
}
