// Screen space reflections, final blur (full res, after ssr_temporal; as AMD FidelityFX SSSR's blur
// pass, idea only): two 3x3 bilateral passes (same plane, similar normal and roughness), the second
// with taps 1 to 3 pixels apart by roughness (1 at SSR_MIRROR_ROUGHNESS, 3 from 0.4): together a
// gapless 5x5 to 9x9 (a single 5x5 with spaced taps read a grid and copied a bright pixel into dots
// 3 pixels apart). Averaged in compressed colors (SsrCompress in pass A, SsrExpand at the end of
// pass B), so a surviving bright pixel isn't smeared into its neighbors. Near mirrors and pixels
// without a reflection pass through linear and are skipped as taps (no mixing of linear and
// compressed values, no mirror bleeding onto rough neighbors). The history keeps the unblurred
// result. Pass A (ssr_blur_a): history -> resolved (free after the temporal pass); pass B
// (ssr_blur_b): resolved -> blurred, read by the composite at t21. Debug views other than
// Reflection pass through.
// Only tiles marked by ssr_hiz_build are blurred (the others have no reflection and aren't
// resolved: taps there are skipped; ssr.hpp).
// Before including: SSR_BLUR_FINAL 0 (pass A) or 1 (pass B).
#include "./ssr_common.hlsli"

Texture2D<float4> view_position : register(t0);     // the game's g_SamplerViewPosition
Texture2D<float4> source : register(t1);            // pass A: ssr_temporal's output, B: pass A's
Texture2D<float4> resolved_surface : register(t2);  // normal (octahedral), roughness (-1 none), hit distance
Texture2D<uint> tiles : register(t3);               // ssr_hiz_build's tile marks, 8x8 pixels per texel
RWTexture2D<float4> output : register(u0);

float4 SsrBlurInput(float4 texel) {
  return SSR_BLUR_FINAL ? texel : float4(SsrCompress(texel.rgb), texel.a);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
  uint2 size;
  output.GetDimensions(size.x, size.y);
  if (any(id.xy >= size)) return;
  if (tiles.Load(int3(id.xy >> 3u, 0)) == 0u) return;

  // Written once: as is where nothing is blurred, else the average at the end.
  const float4 center = source.Load(int3(id.xy, 0));
  const float4 surface = resolved_surface.Load(int3(id.xy, 0));
  const float roughness = surface.z;
  // Debug views other than Reflection; near mirror, or no reflection (-1).
  if (CUSTOM_SSR_DEBUG >= 1.5f || roughness < SSR_MIRROR_ROUGHNESS) {
    output[id.xy] = center;
    return;
  }
  const float3 position = view_position.Load(int3(id.xy, 0)).xyz;
  const float3 normal = SsrOctDecode(surface.xy);
  const float plane_tolerance = 0.02f + 0.01f * SsrDepth(position);
  const int spacing = SSR_BLUR_FINAL
                          ? int(round(lerp(1.f, 3.f, saturate((roughness - SSR_MIRROR_ROUGHNESS) / (0.4f - SSR_MIRROR_ROUGHNESS)))))
                          : 1;

  float4 sum = SsrBlurInput(center);
  float weight_sum = 1.f;
  [unroll]
  for (int y = -1; y <= 1; ++y) {
    [unroll]
    for (int x = -1; x <= 1; ++x) {
      if (x == 0 && y == 0) continue;
      const int2 tap = int2(id.xy) + int2(x, y) * spacing;
      if (any(tap < 0) || any(tap >= int2(size)) || tiles.Load(int3(tap >> 3, 0)) == 0u) continue;
      const float4 tap_surface = resolved_surface.Load(int3(tap, 0));
      if (tap_surface.z < SSR_MIRROR_ROUGHNESS) continue;
      const float plane_error = abs(dot(view_position.Load(int3(tap, 0)).xyz - position, normal)) / plane_tolerance;
      if (plane_error >= 2.5f) continue;
      const float normal_weight = saturate((dot(normal, SsrOctDecode(tap_surface.xy)) - 0.85f) / 0.15f);
      const float weight = exp2(-0.5f * float(x * x + y * y) - plane_error * plane_error) * normal_weight * normal_weight
                           * saturate(1.f - abs(tap_surface.z - roughness) / 0.15f);
      sum += weight * SsrBlurInput(source.Load(int3(tap, 0)));
      weight_sum += weight;
    }
  }
  const float4 average = sum / weight_sum;
  output[id.xy] = SSR_BLUR_FINAL ? float4(SsrExpand(average.rgb), saturate(average.a)) : average;
}
