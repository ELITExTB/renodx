// Sky occlusion (large scale AO) for GT-VBAO, from the top down height maps of the sun shadow
// casters (search: sky_occlusion_search.hlsli). The full res AO temporal pass multiplies the half
// res result in. CORTAO takes the horizons instead (sky_occlusion_horizons).
//
// Per pixel: a horizon search in 4 slices (8 directions; Quality Performance: 2 slices), rotated
// every frame. Each slice integrates the cosine weighted sky above both horizons around the
// surface normal (GTAO slice integral, the zenith as the slice's axis), relative to the same slice
// without occluders, so a wall facing open ground stays at 1 and the directions into its own
// building don't count.
#include "./sky_occlusion_search.hlsli"

Texture2D<float4> g_FullNormalT : register(t21); // full res G-buffer: xyz world normal + 0.5 (unbound: up)
RWTexture2D<float> u_sky : register(u0);         // half resolution

static const uint SKY_STEPS = 6u;

// Integral of cos(theta - gamma) |sin(theta)| from 0 to h (theta from the zenith): the cosine
// weighted sky of one side of a slice, gamma the normal's angle in the slice.
float SliceArc(float h, float gamma) {
  const float arc = 0.25f * (-cos(2.f * h - gamma) + cos(gamma) + 2.f * h * sin(gamma));
  return h >= 0.f ? arc : -arc;
}

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  uint2 half_size;
  u_sky.GetDimensions(half_size.x, half_size.y);
  if (any(vThreadID.xy >= half_size)) return;

  SkySearch search;
  if (!BeginSkySearch(vThreadID.xy, SKY_STEPS, search)) {
    u_sky[vThreadID.xy] = 1.f;
    return;
  }

  // Interleaved gradient noise, new every frame: rotates the directions and jitters the steps.
  float noise = frac(52.9829189f * frac(dot(float2(search.p) + 5.588238f * CUSTOM_FRAME_INDEX,
                                            float2(0.06711056f, 0.00583715f))));

  // Sky space: x = world x, y = -world z, z = up.
  float3 normal = float3(0.f, 0.f, 1.f);
  uint2 normal_size;
  g_FullNormalT.GetDimensions(normal_size.x, normal_size.y);
  if (normal_size.x != 0u) {
    const float3 world = g_FullNormalT.Load(int3(search.p, 0)).xyz - 0.5f;
    if (dot(world, world) > 1e-6f) {
      normal = normalize(float3(world.x, -world.z, world.y));
    }
  }

  const uint slices = CUSTOM_SKY_OCCLUSION_QUALITY >= 1.f ? 4u : 2u;
  float sky = 0.f;
  float open_sky = 0.f;
  for (uint slice = 0u; slice < slices; ++slice) {
    const float angle = (slice + noise) * (AO_PI / slices);
    const float2 direction = float2(cos(angle), sin(angle));
    // Highest horizon on each side (sine of its elevation).
    const float2 max_sin = float2(SkyHorizonSine(search, direction, noise, SKY_STEPS),
                                  SkyHorizonSine(search, -direction, noise, SKY_STEPS));

    // The normal projected into the slice (zenith and direction): its angle from the zenith,
    // towards +direction, and its length as the slice's weight.
    const float2 projected = float2(dot(normal.xy, direction), normal.z);
    const float weight = length(projected);
    const float gamma = atan2(projected.x, projected.y);
    // Horizons as angles from the zenith (+direction positive), limited by the surface itself.
    const float low = gamma - AO_PI_HALF;
    const float high = gamma + AO_PI_HALF;
    const float h1 = max(-acos(max_sin[1]), low);
    const float h2 = max(min(acos(max_sin[0]), high), h1);
    const float open1 = max(-AO_PI_HALF, low);
    const float open2 = max(min(AO_PI_HALF, high), open1);
    sky += weight * (SliceArc(h2, gamma) - SliceArc(h1, gamma));
    open_sky += weight * (SliceArc(open2, gamma) - SliceArc(open1, gamma));
  }
  // Surfaces that face away from the sky (ceilings) get none to lose.
  const float visibility = open_sky > 1e-4f ? saturate(sky / open_sky) : 1.f;
  u_sky[vThreadID.xy] = lerp(1.f, visibility, saturate(CUSTOM_SKY_OCCLUSION) * SkyEdgeFade(search.far_uv));
}
