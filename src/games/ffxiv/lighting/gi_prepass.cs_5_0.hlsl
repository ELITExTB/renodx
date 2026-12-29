// Screen space GI, prepass (half res): gathers per texel what the other passes read many times,
// so they stay in small, cache friendly half res textures instead of the full res G-buffer:
//   geometry: view position (xyz as float bits, 0 for sky) and the packed view space normal (w),
//   light: the previous frame's scene color at that position (reprojected, linear, capped), only if
//          last frame saw the same surface there (previous_positions.hpp; else, in motion, an edge
//          took the light of the wall behind it: none instead).
#include "./gi_common.hlsli"

Texture2D<float4> view_position : register(t0);  // the game's g_SamplerViewPosition (full res)
Texture2D<float4> gbuffer : register(t1);        // the game's G-buffer 0: world normal + 0.5
Texture2D<float4> radiance : register(t2);       // previous frame's scene color (sqrt encoded)
Texture2D<float4> previous_position : register(t3);  // last frame's view positions (full res), unbound without
RWTexture2D<uint4> geometry : register(u0);
RWTexture2D<float4> light : register(u1);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
  uint2 size;
  geometry.GetDimensions(size.x, size.y);
  if (any(id.xy >= size)) return;
  uint2 full_size;
  view_position.GetDimensions(full_size.x, full_size.y);

  const int2 pixel = min(GiFullPixel(id.xy), int2(full_size) - 1);
  const float3 position = view_position.Load(int3(pixel, 0)).xyz;
  if (!GiIsSurface(position)) {
    geometry[id.xy] = 0u;
    light[id.xy] = 0.f;
    return;
  }
  const float3 normal = GiViewNormal(gbuffer.Load(int3(pixel, 0)));
  geometry[id.xy] = uint4(asuint(position), GiPackNormal(normal));

  float3 color = 0.f;
  const float3 expected = GiViewToPrevView(position);
  const float4 clip = GiTransform(GI_PROJECTION_PREV, expected);
  if (clip.w > 0.f) {
    uint2 radiance_size;
    radiance.GetDimensions(radiance_size.x, radiance_size.y);
    uint2 previous_size;
    previous_position.GetDimensions(previous_size.x, previous_size.y);
    const float2 previous = GiClipToPixel(clip);
    if (all(previous >= 0.f) && all(previous < float2(radiance_size))
        && (any(previous_size != full_size)
            || GiReprojectionError(previous_position.Load(int3(int2(previous), 0)).xyz, expected) <= 1.f)) {
      const float3 encoded = max(radiance.Load(int3(int2(previous), 0)).rgb, 0.f) / max(gi_common[3].x, 1e-4f);
      // Squared back to linear; capped so single bright texels (sun glints, lamps) don't sparkle.
      color = min(encoded * encoded, 16.f);
    }
  }
  light[id.xy] = float4(color, 0.f);
}
