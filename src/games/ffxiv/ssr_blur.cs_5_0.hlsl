// Screen space reflections, final blur (full res, after ssr_temporal; as AMD FidelityFX SSSR's blur
// pass, idea only). The frame average still leaves some grain on rough surfaces; a 5x5 bilateral
// blur (same plane, similar normal and roughness) whose tap spacing grows with roughness (1 pixel
// at SSR_MIRROR_ROUGHNESS to 3 at 0.4: a rough reflection is blurry anyway) smooths it. Near mirrors
// are left sharp. The history keeps the unblurred result, so the blur doesn't pile up over frames.
// Output: premultiplied color (rgb * confidence, confidence), read by the composite at t21.
// Debug views other than Reflection pass through.
#include "./ssr_common.hlsli"

Texture2D<float4> view_position : register(t0);     // the game's g_SamplerViewPosition
Texture2D<float4> temporal : register(t1);          // ssr_temporal's output
Texture2D<float4> resolved_surface : register(t2);  // normal (octahedral), roughness (-1 none), hit distance
RWTexture2D<float4> output : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
  uint2 size;
  output.GetDimensions(size.x, size.y);
  if (any(id.xy >= size)) return;

  const float4 center = temporal.Load(int3(id.xy, 0));
  output[id.xy] = center;
  if (CUSTOM_SSR_DEBUG >= 1.5f) return;
  const float4 surface = resolved_surface.Load(int3(id.xy, 0));
  const float roughness = surface.z;
  if (roughness < SSR_MIRROR_ROUGHNESS) return;  // near mirror, or no reflection (-1)
  const float3 position = view_position.Load(int3(id.xy, 0)).xyz;
  const float3 normal = SsrOctDecode(surface.xy);
  const float plane_tolerance = 0.02f + 0.01f * SsrDepth(position);
  const float spacing = lerp(1.f, 3.f, saturate((roughness - SSR_MIRROR_ROUGHNESS) / (0.4f - SSR_MIRROR_ROUGHNESS)));

  float4 sum = center;
  float weight_sum = 1.f;
  [unroll]
  for (int y = -2; y <= 2; ++y) {
    [unroll]
    for (int x = -2; x <= 2; ++x) {
      if (x == 0 && y == 0) continue;
      const int2 tap = int2(id.xy) + int2(round(float2(x, y) * spacing));
      if (any(tap < 0) || any(tap >= int2(size))) continue;
      const float4 tap_surface = resolved_surface.Load(int3(tap, 0));
      if (tap_surface.z < 0.f) continue;
      const float plane_error = abs(dot(view_position.Load(int3(tap, 0)).xyz - position, normal)) / plane_tolerance;
      if (plane_error >= 2.5f) continue;
      const float normal_weight = saturate((dot(normal, SsrOctDecode(tap_surface.xy)) - 0.85f) / 0.15f);
      const float weight = exp2(-0.5f * float(x * x + y * y) - plane_error * plane_error) * normal_weight * normal_weight
                           * saturate(1.f - abs(tap_surface.z - roughness) / 0.15f);
      sum += weight * temporal.Load(int3(tap, 0));
      weight_sum += weight;
    }
  }
  output[id.xy] = sum / weight_sum;
}
