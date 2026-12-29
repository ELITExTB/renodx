// Sky horizons for CORTAO (search: sky_occlusion_search.hlsli), dispatched before the CORTAO main
// pass, which tests its 16 rays against them (ao_cortao_main.hlsli). Per half res texel the sine of
// the highest occluder in 8 directions (SkyHorizon), 0 for the sky and outside the far map.
// Quality Performance: 4 steps per direction instead of 6.
#include "./sky_occlusion_search.hlsli"

RWTexture2D<uint2> u_horizons : register(u0);  // half resolution

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  uint2 half_size;
  u_horizons.GetDimensions(half_size.x, half_size.y);
  if (any(vThreadID.xy >= half_size)) return;

  const uint steps = CUSTOM_SKY_OCCLUSION_QUALITY >= 1.f ? 6u : 4u;
  SkySearch search;
  if (!BeginSkySearch(vThreadID.xy, steps, search)) {
    u_horizons[vThreadID.xy] = uint2(0u, 0u);
    return;
  }

  const float offset = SkyAzimuthOffset(vThreadID.xy);
  // Direction k at (k + offset) * 45 degrees: the first from one sincos, each next one turned by 45.
  float2 direction;
  sincos(offset * (AO_PI * 0.25f), direction.y, direction.x);
  uint2 packed = uint2(0u, 0u);
  for (uint k = 0u; k < SKY_HORIZON_DIRECTIONS; ++k) {
    const uint encoded = uint(saturate(SkyHorizonSine(search, direction, offset, steps)) * 255.f + 0.5f);
    direction = float2(direction.x - direction.y, direction.x + direction.y) * 0.70710678f;
    const uint shifted = encoded << ((k & 3u) * 8u);
    if (k < 4u) {
      packed.x |= shifted;
    } else {
      packed.y |= shifted;
    }
  }
  u_horizons[vThreadID.xy] = packed;
}
