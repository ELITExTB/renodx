// Snow cover (puddles.hpp): where it lies, and its normals. Dispatched behind the puddle mask, with the same
// inputs (but the roofs of snow_roofs): the game itself only draws the flakes.
//
// Snow lies on every background surface and all grass that faces up and sees the sky: less the steeper it is, none
// under roofs (snow_roofs), below water and on what glows. It starts everywhere at once, as loose grains that close
// into a cover; that one gets deeper then and hides the structure below. Below the edges of roofs it thins out.
//
// Out: xy the snow's normal (world x and z, * 0.5 + 0.5), z the cover where G-buffer 4 takes the normal
// too, w the cover. With the Debug View on Snow: xyz its color, w 0.
#include "../core/reflection_normal.hlsli"
#include "./parallax_shadow.hlsli"
#include "./puddles_common.hlsli"
#include "./puddles_cover_map.hlsli"
#include "./puddles_noise.hlsli"
#include "./puddles_surface.hlsli"
#include "./puddles_water_map.hlsli"
#include "./snow_relief.hlsli"

Texture2D<float4> g_GBuffer1T : register(t21);
Texture2D<float4> g_GBuffer4T : register(t22);
Texture2D<float4> g_GBuffer3T : register(t25);
RWTexture2D<float4> u_snow : register(u0);

static const float GRAIN_SIZE = 0.02f;  // meters
static const float GRAIN_SOFTNESS = 1.5f;  // of their edges, in shares of the area
static const float CLOSED_LEVEL = 0.7f;  // no ground shows from here on
static const float SWELL_SIZE = 1.8f;  // meters, the depth differs a little from place to place
static const float SWELL = 0.1f;
static const float MOUND_SIZE = 0.6f;  // meters
static const float MOUND_SLOPE = 0.12f;
static const float LEAST_RELIEF = 0.25f;  // of the normal map, on the deepest snow

// Integral of smoothstep(0, GRAIN_SOFTNESS, x) from 0.
float GrainIntegral(float x) {
  const float edge = saturate(x / GRAIN_SOFTNESS);
  return GRAIN_SOFTNESS * edge * edge * edge * (1.f - 0.5f * edge) + max(x - GRAIN_SOFTNESS, 0.f);
}

// 0..1: open to the sky by snow_roofs (its height and tiles bound as the cover map). baked: the game's sky
// visibility, one value for a whole object with hard edges to the next, so only beyond that map or without it. Over
// 4x4 nodes with cubic weights: the drift thins out from the edge of a roof to about 2 m below it, and a single cell
// hardly moves it.
float SkyExposure(float3 world, float3 camera, float baked) {
  static const int NODE_CELLS = 3;  // 1.5 m apart
  uint2 map_size;
  g_CoverTileT.GetDimensions(map_size.x, map_size.y);
  if (map_size.x == 0u) return baked;

  const float2 position = (world.xz / COVER_CELL - 0.5f) / NODE_CELLS;
  const float2 f = frac(position);
  const float2 g = 1.f - f;
  const float2 weights[4] = {g * g * g / 6.f, (4.f - 6.f * f * f + 3.f * f * f * f) / 6.f,
                             (4.f - 6.f * g * g + 3.f * g * g * g) / 6.f, f * f * f / 6.f};
  float covered = 0.f;
  float known = 0.f;  // not the cells without a caster yet (in the shadow of something higher, or never lit)
  [unroll]
  for (int y = 0; y < 4; ++y) {
    [unroll]
    for (int x = 0; x < 4; ++x) {
      const int2 cell = (int2(floor(position)) + int2(x, y) - 1) * NODE_CELLS;
      const int3 texel = int3(WorldMapTexel(cell), 0);
      if (g_CoverTileT.Load(texel) == CoverTile(cell)) {
        const float weight = weights[x].x * weights[y].y;
        known += weight;
        covered += weight * saturate(g_CoverHeightT.Load(texel) - world.y - COVER_MIN_HEIGHT);
      }
    }
  }
  const float2 edge = abs(world.xz - camera.xz) / SKY_NEAR_HALF_EXTENT;
  // Half covered is the edge itself: full snow there. The root draws the end out. With less than half of the cells
  // known they count less and less, open below a quarter: with a low sun single leaves are lit and the open ground
  // below them isn't.
  return lerp(baked, sqrt(saturate(2.f - 2.f * covered / max(known, 0.5f))),
              saturate((1.f - max(edge.x, edge.y)) / 0.05f));
}

static const float SNOW_DEBUG_VIEW = 4.f;

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  const int2 pixel = int2(vThreadID.xy);
  if (any(pixel >= int2(g_ScreenParameter[1].xy))) return;

  u_snow[pixel] = 0.f;
  const bool is_grass = ShaderType(pixel) == SHADER_TYPE_GRASS && g_DepthT.Load(int3(pixel, 0)).x > 0.f;
  if (!is_grass && !IsBackground(pixel)) return;
  // Emissive (.w > 0, .rgb the color's root, which the composite adds whatever .w is): only what glows visibly
  // stays free, others have a trace.
  const float4 second = g_GBuffer4T.Load(int3(pixel, 0));
  const bool is_emissive = second.w > 0.f;
  const bool is_glowing = is_emissive && dot(second.rgb * second.rgb, float3(0.299f, 0.587f, 0.114f)) > 0.03f;
  if (is_glowing && CUSTOM_PUDDLE_DEBUG != SNOW_DEBUG_VIEW) return;

  const float3 relief = normalize(g_GBufferT.Load(int3(pixel, 0)).xyz - 0.5f);
  // The mesh's own normal without the normal map, where there is one that fits.
  const float4 material = g_GBuffer1T.Load(int3(pixel, 0));
  const bool has_second = HasReflectionNormal(material, second);
  const float3 second_normal = normalize(second.xyz - 0.5f);
  const float3 mesh = has_second && dot(second_normal, relief) > 0.3f ? second_normal : relief;
  const float flatness = smoothstep(0.35f, 0.8f, mesh.y);
  if (flatness <= 0.f && CUSTOM_PUDDLE_DEBUG != SNOW_DEBUG_VIEW) return;

  const float3 camera = float3(g_camera[3].w, g_camera[4].w, g_camera[5].w);
  const float3 view = ViewPosition(pixel);
  const float3 world = WorldPosition(view);
  const float3 to_camera = normalize(camera - world);
  // Undersides of leaves have the normals of their upper sides: the triangle's own tells. Where the two agree the
  // mesh's does as well, without the depth's noise; it can't where all leaves of a tree point up.
  float ignored;
  const float3 surface = SurfaceNormal(pixel, int2(g_ScreenParameter[1].xy), view, ignored);
  // Between 40 and 80 m the triangle's fades out, on far ground it is too rough.
  const float upper_side = lerp(smoothstep(-0.2f, -0.05f, dot(surface, to_camera)), 1.f,
                                saturate(length(view) / 40.f - 1.f))
                           * lerp(1.f, smoothstep(-0.3f, -0.1f, dot(mesh, to_camera)),
                                  smoothstep(0.5f, 0.8f, dot(surface, mesh)));
  const ParallaxData parallax = DecodeParallax(g_GBuffer3T.Load(int3(pixel, 0)).z);
  const float baked = smoothstep(0.05f, 0.4f, parallax.sky_visibility);
  const float exposure = SkyExposure(world, camera, baked);
  const float dry = 1.f - Submerged(world);
  if (CUSTOM_PUDDLE_DEBUG == SNOW_DEBUG_VIEW) {
    // What keeps the snow away.
    const float least = min(min(flatness, upper_side), min(exposure, dry));
    float3 color = 1.f;
    if (is_glowing) {
      color = float3(1.f, 0.f, 0.f);
    } else if (least > 0.5f) {
      color = is_grass ? float3(0.f, 1.f, 0.f) : 1.f;
    } else if (least == flatness) {
      color = float3(1.f, 1.f, 0.f);
    } else if (least == upper_side) {
      color = float3(1.f, 0.f, 1.f);
    } else {
      color = least == exposure ? float3(0.f, 0.f, 1.f) : float3(0.f, 1.f, 1.f);
    }
    u_snow[pixel] = float4(color, 0.f);
    return;
  }
  const float place = flatness * upper_side * exposure * dry;
  if (CUSTOM_SNOW_LEVEL * place <= 0.f) return;

  // Size of the pixel on the surface, in meters.
  const float pixel_size = abs(view.z) * 2.f * abs(g_camera[15].y) * g_ScreenParameter[1].w
                           / max(dot(mesh, to_camera), 0.1f);
  const float level = CUSTOM_SNOW_LEVEL
                      * lerp(1.f - SWELL, 1.f + SWELL, GroundHeight(world.xz / SWELL_SIZE, pixel_size / SWELL_SIZE));
  const float bare = saturate(1.f - level / CLOSED_LEVEL);
  const float share = (1.f - bare * sqrt(bare)) * place;

  // Slopes of the normal map catch less.
  const float bias = (relief.y - mesh.y) * 0.3f * bare;
  const float2 grains = world.xz / GRAIN_SIZE;
  const float footprint = pixel_size / GRAIN_SIZE;
  const bool has_color = is_emissive || material.x >= 1.f;
  float cover;
  [branch]
  if (has_color) {
    // G-buffer 4 holds a color there, which doesn't mix with a normal: whole grains, larger ones far away.
    const float size = max(log2(8.f * footprint), 0.f);
    const float scale = exp2(floor(size));
    const float blend = frac(size);
    const float mixed = lerp(GroundHeight(grains / scale, footprint / scale),
                             GroundHeight(grains / (2.f * scale), footprint / (2.f * scale)), blend);
    // The mean of two even distributions isn't even: back to one, else there is less snow between two sizes.
    const float least = max(min(blend, 1.f - blend), 1e-3f);
    const float low = min(mixed, 1.f - mixed);
    const float even = low < least ? low * low / (2.f * least * (1.f - least)) : (low - 0.5f * least) / (1.f - least);
    // A little more than the share: closed on gentle slopes too, as the others.
    cover = step(1.f, share * 1.25f + bias + (mixed < 0.5f ? even : 1.f - even));
  } else {
    const float reach = share * (1.f + GRAIN_SOFTNESS) + bias;
    // Far away a pixel holds many grains: their mean.
    cover = lerp(smoothstep(0.f, GRAIN_SOFTNESS, reach - 1.f + GroundHeight(grains, footprint)),
                 GrainIntegral(reach) - GrainIntegral(reach - 1.f), saturate((footprint - 0.1f) / 0.3f));
  }
  if (cover <= 0.f) return;

  const float2 position = world.xz / MOUND_SIZE;
  const float2 mounds = float2(GradientNoise(position), GradientNoise(position + 37.7f))
                        * (MOUND_SLOPE * saturate(level) * saturate(2.f - 4.f * pixel_size / MOUND_SIZE));
  const float3 normal = normalize(lerp(mesh, relief, lerp(LEAST_RELIEF, 1.f, SnowRelief(level)))
                                  + float3(mounds.x, 0.f, mounds.y));
  u_snow[pixel] = float4(normal.xz * 0.5f + 0.5f, (has_second || has_color) ? cover : 0.f, cover);
}
