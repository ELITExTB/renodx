// Sky occlusion (large scale AO) from the top down height maps of the sun shadow casters.
// Dispatched behind the game's AO main pass (0xB88AE7DF) like the full res AO, so its constants
// are still bound: cConstant0 (b1, depth unpack and uv -> view ray). t27 is the sky data written by
// sky_occlusion_build, t28/t29 the near and far height maps with their max mips.
//
// Half resolution (one thread per 2x2 pixels, at the top left one): the result is smooth, and the
// full res AO temporal pass that multiplies it in also smooths the per pixel rotation.
// Per pixel: a horizon search in 4 slices (8 directions; Quality Performance: 2 slices) from 1 m
// to the range, rotated every frame. Each slice integrates the cosine weighted sky above both
// horizons around the surface normal (GTAO slice integral, the zenith as the slice's axis), relative
// to the same slice without occluders, so a wall facing open ground stays at 1 and the directions
// into its own building don't count. Occluders inside the AO's radius are left to the screen space
// AO (CORTAO / GT-VBAO): they would be counted twice. Samples start 1 m away so a character's own
// silhouette (head above the face, body above the feet) doesn't count as cover. Each step reads the
// near map while it is inside it, the far map beyond, at the mip whose texels are about an eighth of
// its distance: the max filtered mips keep the cover, and far steps stay cache friendly.
#include "./ao_full_common.hlsli"
#include "./sky_occlusion_common.hlsli"

cbuffer cConstant0 : register(b1) {
  float4 cConstant0[6] : packoffset(c0);  // [1].xy depth unpack, [3] uv -> view ray
}

Texture2D<float4> g_FullDepthT : register(t20);  // full res hardware depth
Texture2D<float4> g_FullNormalT : register(t21); // full res G-buffer: xyz world normal + 0.5 (unbound: up)
Buffer<float4> g_SkyData : register(t27);
Texture2D<uint> g_NearMapT : register(t28);      // EncodeSkyHeight, 0 = no caster; max mips
Texture2D<uint> g_FarMapT : register(t29);
RWTexture2D<float> u_sky : register(u0);         // half resolution

static const uint SKY_STEPS = 6u;
static const float SKY_MIN_DISTANCE = 1.f;   // meters
static const float SKY_HEIGHT_BIAS = 0.5f;   // meters: the surface's own texels and gentle slopes

// Integral of cos(theta - gamma) |sin(theta)| from 0 to h (theta from the zenith): the cosine
// weighted sky of one side of a slice, gamma the normal's angle in the slice.
float SliceArc(float h, float gamma) {
  const float arc = 0.25f * (-cos(2.f * h - gamma) + cos(gamma) + 2.f * h * sin(gamma));
  return h >= 0.f ? arc : -arc;
}

uint LoadSkyMap(Texture2D<uint> map, float2 uv, float meters_per_texel, float distance) {
  const uint mip = (uint)clamp(floor(log2(distance / (8.f * meters_per_texel))), 0.f, float(SKY_HEIGHT_MAP_MIPS - 1u));
  return map.Load(int3(int2(uv * (SKY_HEIGHT_MAP_SIZE / float(1u << mip))), mip));
}

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  uint2 size, half_size;
  g_FullDepthT.GetDimensions(size.x, size.y);
  u_sky.GetDimensions(half_size.x, half_size.y);
  if (any(vThreadID.xy >= half_size)) return;
  const int2 p = min(int2(vThreadID.xy) * 2, int2(size) - 1);

  float device_depth = g_FullDepthT.Load(int3(p, 0)).x;
  float z = cConstant0[1].x / (cConstant0[1].y - device_depth);
  if (!(z > 0.f && z < 60000.f)) {  // sky
    u_sky[vThreadID.xy] = 1.f;
    return;
  }

  // The AO's view space has z forward, the game's main view looks down -z.
  float2 uv = (float2(p) + 0.5f) / float2(size);
  float4 main_view = float4((cConstant0[3].xy * uv + cConstant0[3].zw) * z, -z, 1.f);
  float3 pixel = mul(LoadSkyMatrix(g_SkyData, SKY_DATA_MAIN_VIEW), main_view).xyz;
  const float4 near_map = g_SkyData[SKY_DATA_NEAR_MAP];
  const float4 far_map = g_SkyData[SKY_DATA_FAR_MAP];
  const float2 pixel_far_uv = SkyMapUv(pixel.xy, far_map);
  if (!InsideSkyMap(pixel_far_uv) || pixel.z >= 1.f) {
    u_sky[vThreadID.xy] = 1.f;
    return;
  }

  const float range = g_SkyData[SKY_DATA_PARAMS].x;
  const float max_distance = CUSTOM_SKY_OCCLUSION_RANGE;
  const float near_texel = 2.f * near_map.z / SKY_HEIGHT_MAP_SIZE;
  const float far_texel = 2.f * far_map.z / SKY_HEIGHT_MAP_SIZE;
  const float pixel_height = (1.f - saturate(pixel.z)) * range;  // above the bottom of the range

  // Interleaved gradient noise, new every frame: rotates the directions and jitters the steps.
  float noise = frac(52.9829189f * frac(dot(float2(p) + 5.588238f * CUSTOM_FRAME_INDEX,
                                            float2(0.06711056f, 0.00583715f))));
  float growth = log2(max_distance / SKY_MIN_DISTANCE) / SKY_STEPS;

  // Occluders inside the AO's radius belong to the screen space AO.
  float ao_radius = AoEffectRadius(cConstant0[0], z);
  if (CUSTOM_AO_MODE == 2.f) {  // CORTAO also limits the radius on screen (CORTAOMainPass.h)
    const float max_apparent = abs(cConstant0[3].y) * 0.2f;
    ao_radius = min(ao_radius, z * max_apparent * rsqrt(max_apparent * max_apparent + 1.f));
  }
  const float ao_radius_sq = ao_radius * ao_radius;

  // Sky space: x = world x, y = -world z, z = up.
  float3 normal = float3(0.f, 0.f, 1.f);
  uint2 normal_size;
  g_FullNormalT.GetDimensions(normal_size.x, normal_size.y);
  if (normal_size.x != 0u) {
    const float3 world = g_FullNormalT.Load(int3(p, 0)).xyz - 0.5f;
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
    float2 max_sin = 0.f;
    [unroll]
    for (uint side = 0u; side < 2u; ++side) {
      const float2 side_direction = side == 0u ? direction : -direction;
      [unroll]
      for (uint s = 0u; s < SKY_STEPS; ++s) {
        float distance = SKY_MIN_DISTANCE * exp2((s + frac(noise + s * 0.618034f)) * growth);
        float2 sample_xy = pixel.xy + side_direction * distance;
        float2 near_uv = SkyMapUv(sample_xy, near_map);
        float2 far_uv = SkyMapUv(sample_xy, far_map);
        uint encoded = 0u;
        if (InsideSkyMap(near_uv)) {
          encoded = LoadSkyMap(g_NearMapT, near_uv, near_texel, distance);
        } else if (InsideSkyMap(far_uv)) {
          encoded = LoadSkyMap(g_FarMapT, far_uv, far_texel, distance);
        }
        if (encoded == 0u) continue;  // no caster (or outside both maps)
        float height = DecodeSkyHeight(encoded) * range - pixel_height;
        if (distance * distance + height * height < ao_radius_sq) continue;
        height -= SKY_HEIGHT_BIAS;
        if (height > 0.f) max_sin[side] = max(max_sin[side], height * rsqrt(height * height + distance * distance));
      }
    }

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

  // Fades out over the outer 15% of the far map: no hard square edge in the distance (the search
  // there also runs out of the map).
  const float2 edge = abs(pixel_far_uv * 2.f - 1.f);
  const float fade = saturate((1.f - max(edge.x, edge.y)) / 0.15f);
  u_sky[vThreadID.xy] = lerp(1.f, visibility, saturate(CUSTOM_SKY_OCCLUSION) * fade);
}
