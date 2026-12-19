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
// Each 8x8 group loads its tile and the taps' border (1 pixel in pass A, 3 in pass B) once into
// group shared memory, already prepared (compressed color, decoded normal); the taps read it there.
// Groups without a blurred pixel skip that load.
// Before including: SSR_BLUR_FINAL 0 (pass A) or 1 (pass B).
#include "./ssr_common.hlsli"

Texture2D<float4> view_position : register(t0);     // the game's g_SamplerViewPosition
Texture2D<float4> source : register(t1);            // pass A: ssr_temporal's output, B: pass A's
Texture2D<float4> resolved_surface : register(t2);  // normal (octahedral), roughness (-1 none), hit distance
RWTexture2D<float4> output : register(u0);

// Macros: fxc needs literal array sizes for group shared memory.
#if SSR_BLUR_FINAL
#define BLUR_BORDER 3  // the widest tap spacing
#define BLUR_TILE 14
#define BLUR_TEXELS 196
#else
#define BLUR_BORDER 1
#define BLUR_TILE 10
#define BLUR_TEXELS 100
#endif

groupshared float4 gs_color[BLUR_TEXELS];    // the averaged value (pass A: compressed)
groupshared float4 gs_surface[BLUR_TEXELS];  // xyz normal, w roughness (below SSR_MIRROR_ROUGHNESS: no tap)
groupshared float3 gs_position[BLUR_TEXELS];
groupshared uint gs_any_blurred;  // a pixel of the 8x8 tile is blurred (else nothing is loaded)

float4 SsrBlurInput(float4 texel) {
  return SSR_BLUR_FINAL ? texel : float4(SsrCompress(texel.rgb), texel.a);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID, uint3 group_id : SV_GroupID, uint3 group_thread : SV_GroupThreadID,
          uint group_index : SV_GroupIndex) {
  uint2 size;
  output.GetDimensions(size.x, size.y);

  // Tiles without a blurred pixel (sky, no or mirror reflections) load nothing. No early return
  // before the group syncs.
  if (group_index == 0u) gs_any_blurred = 0u;
  GroupMemoryBarrierWithGroupSync();
  const bool inside = all(id.xy < size);
  const float4 center_source = inside ? source.Load(int3(id.xy, 0)) : 0.f;
  const bool blurred = inside && CUSTOM_SSR_DEBUG < 1.5f && resolved_surface.Load(int3(id.xy, 0)).z >= SSR_MIRROR_ROUGHNESS;
  if (blurred) gs_any_blurred = 1u;
  GroupMemoryBarrierWithGroupSync();

  // The tile with its border (outside the screen: no tap).
  const int2 tile_origin = int2(group_id.xy * 8u) - BLUR_BORDER;
  const uint texels = gs_any_blurred != 0u ? BLUR_TEXELS : 0u;
  for (uint i = group_index; i < texels; i += 64u) {
    const int2 texel = tile_origin + int2(i % BLUR_TILE, i / BLUR_TILE);
    float4 surface = float4(0.f, 0.f, 0.f, -1.f);
    float4 color = 0.f;
    float3 position = 0.f;
    if (all(texel >= 0) && all(texel < int2(size))) {
      const float4 packed = resolved_surface.Load(int3(texel, 0));
      surface.w = packed.z;
      if (packed.z >= SSR_MIRROR_ROUGHNESS) {
        surface.xyz = SsrOctDecode(packed.xy);
        color = SsrBlurInput(source.Load(int3(texel, 0)));
        position = view_position.Load(int3(texel, 0)).xyz;
      }
    }
    gs_color[i] = color;
    gs_surface[i] = surface;
    gs_position[i] = position;
  }
  GroupMemoryBarrierWithGroupSync();

  if (!inside) return;
  output[id.xy] = center_source;
  if (!blurred) return;  // near mirror, no reflection (-1), or a debug view other than Reflection
  const int center = (int(group_thread.y) + BLUR_BORDER) * BLUR_TILE + int(group_thread.x) + BLUR_BORDER;
  const float roughness = gs_surface[center].w;
  const float3 position = gs_position[center];
  const float3 normal = gs_surface[center].xyz;
  const float plane_tolerance = 0.02f + 0.01f * SsrDepth(position);
  const int spacing = SSR_BLUR_FINAL
                          ? int(round(lerp(1.f, 3.f, saturate((roughness - SSR_MIRROR_ROUGHNESS) / (0.4f - SSR_MIRROR_ROUGHNESS)))))
                          : 1;

  float4 sum = gs_color[center];
  float weight_sum = 1.f;
  [unroll]
  for (int y = -1; y <= 1; ++y) {
    [unroll]
    for (int x = -1; x <= 1; ++x) {
      if (x == 0 && y == 0) continue;
      const int tap = center + (y * BLUR_TILE + x) * spacing;
      const float4 tap_surface = gs_surface[tap];
      if (tap_surface.w < SSR_MIRROR_ROUGHNESS) continue;
      const float plane_error = abs(dot(gs_position[tap] - position, normal)) / plane_tolerance;
      if (plane_error >= 2.5f) continue;
      const float normal_weight = saturate((dot(normal, tap_surface.xyz) - 0.85f) / 0.15f);
      const float weight = exp2(-0.5f * float(x * x + y * y) - plane_error * plane_error) * normal_weight * normal_weight
                           * saturate(1.f - abs(tap_surface.w - roughness) / 0.15f);
      sum += weight * gs_color[tap];
      weight_sum += weight;
    }
  }
  const float4 average = sum / weight_sum;
  output[id.xy] = SSR_BLUR_FINAL ? float4(SsrExpand(average.rgb), saturate(average.a)) : average;
}
