// Rain puddles (puddles.hpp): where they are, and where roofs keep the ground dry. Dispatched behind the
// game's velocity pass 0x4C699FFE, whose camera (b0), screen size (b1) and depth (t0) are still bound.
//
// The game has one wetness for the whole world; every background material writes it to G-buffer 1 .w,
// times "faces up" and a sky visibility baked into the mesh. Puddles lie on level ground where it is wet.
// Their shape is noise fixed in the world; more wetness raises the water, slopes lower it. The slope is
// taken over a meter (flatness map): per pixel it jumps between the triangles of uneven ground, whose edges
// then cut straight through the puddles, and around the pixel on screen it depends on the view.
// Water fills the joints of the parallax relief first and leaves the stones for last.
//
// Out: x puddle, y share of the wetness to take away, z puddle where G-buffer 4 holds a second normal,
// w the game's wetness (debug view).
#include "../core/reflection_normal.hlsli"
#include "./parallax_shadow.hlsli"
#include "./puddles_common.hlsli"
#include "./puddles_cover_map.hlsli"
#include "./puddles_noise.hlsli"
#include "./puddles_surface.hlsli"
#include "./puddles_water_map.hlsli"

Texture2D<float4> g_GBuffer1T : register(t21);
Texture2D<float4> g_GBuffer4T : register(t22);
Texture2D<uint> g_FlatnessT : register(t25);  // puddles_flatness
Texture2D<uint> g_GroundT : register(t27);    // puddles_ground, the ground the flatness belongs to
Texture2D<float4> g_GBuffer3T : register(t28);
RWTexture2D<float4> u_mask : register(u0);
RWTexture2D<float2> u_ripples : register(u1);  // world x and z of the water's normal, by RIPPLE_NORMAL

static const float RIPPLE_SLOPE = 0.4f;  // of the highest rings

// How level the ground is around a point, from the flatness map; false: not known yet, or the map holds
// another floor there (a bridge above the point, the ground below it).
bool GroundFlatness(float3 world, out float flatness) {
  // 3x3 cells with quadratic weights, as far as they are known.
  const float2 position = world.xz / GROUND_CELL;
  const float2 f = frac(position);
  const float2 weights[3] = {0.5f * (1.f - f) * (1.f - f), 0.75f - (f - 0.5f) * (f - 0.5f), 0.5f * f * f};
  float2 sums = 0.f;
  [unroll]
  for (int y = 0; y < 3; ++y) {
    [unroll]
    for (int x = 0; x < 3; ++x) {
      const int2 cell = int2(floor(position)) + int2(x - 1, y - 1);
      const int3 texel = int3(WorldMapTexel(cell), 0);
      const uint tile = GroundTile(cell);
      float height;  // above the point
      float cell_flatness;
      if (!DecodeGround(g_GroundT.Load(texel), tile, world.y, height) || abs(height) > 1.f
          || !DecodeFlatness(g_FlatnessT.Load(texel), tile, cell_flatness)) {
        continue;
      }
      sums += weights[x].x * weights[y].y * float2(cell_flatness, 1.f);
    }
  }
  flatness = sums.x / max(sums.y, 1e-6f);
  return sums.y > 0.f;
}

// Slope of the water around the rings of rain drops, height per meter along world x and z. Each layer drops
// one into every cell and period, at a random place where its ring stays inside the cell.
float2 RainRipples(float2 position, float pixel_size) {
  static const uint LAYERS = 6u;
  static const float CELL = 1.1f;     // meters
  static const float PERIOD = 0.8f;   // seconds, a whole number of them in CUSTOM_PUDDLE_TIME's 64
  static const uint CYCLES = 80u;
  static const float SPEED = 0.35f;   // meters per second
  static const float WAVE_LENGTH = 0.06f;
  static const float WIDTH = 0.045f;  // of the ring
  static const float MARGIN = (SPEED * PERIOD + 2.f * WIDTH) / CELL;

  float2 slope = 0.f;
  [unroll]
  for (uint layer = 0u; layer < LAYERS; ++layer) {
    const float2 p = position / CELL + layer * float2(0.7549f, 0.5698f);
    const int2 cell = int2(floor(p));
    const uint2 seed = uint2(cell) + layer * uint2(7919u, 104729u);
    const float time = CUSTOM_PUDDLE_TIME / PERIOD + float(Hash(seed).x & 0xFFFFu) / 65536.f;
    const uint2 random = Hash(seed + (uint(time) % CYCLES + 1u) * uint2(3571u, 6101u));
    const float2 center = lerp(MARGIN, 1.f - MARGIN, float2(random & 0xFFFFu) / 65535.f);
    const float2 offset = (p - cell - center) * CELL;
    const float distance = length(offset);
    const float age = frac(time);
    const float wave = distance - age * PERIOD * SPEED;
    // A third of the drops is left out: no regular beat.
    const float strength = (random.x >> 16u) % 3u != 0u ? (1.f - age) * (1.f - age) * saturate(age * 10.f) : 0.f;
    slope += offset / max(distance, 1e-4f)
             * (strength * exp(-wave * wave / (WIDTH * WIDTH)) * sin(wave * (6.2831853f / WAVE_LENGTH)));
  }
  return slope * (CUSTOM_PUDDLE_RIPPLES * RIPPLE_SLOPE * saturate(2.f - 4.f * pixel_size / WAVE_LENGTH));
}

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  const int2 pixel = int2(vThreadID.xy);
  const int2 size = int2(g_ScreenParameter[1].xy);
  if (any(pixel >= size)) return;

  u_mask[pixel] = 0.f;
  u_ripples[pixel] = 0.f;
  const float4 material = g_GBuffer1T.Load(int3(pixel, 0));
  if (material.w <= 0.f || !IsBackground(pixel)) return;

  const float3 view = ViewPosition(pixel);
  const float3 world = WorldPosition(view);
  float pixel_size;
  const float3 normal = SurfaceNormal(pixel, size, view, pixel_size);
  const float cover = CUSTOM_PUDDLE_DRY != 0.f
                          ? Cover(world, 0.f, float3(g_camera[3].w, g_camera[4].w, g_camera[5].w))
                                * smoothstep(0.6f, 0.9f, normal.y)
                          : 0.f;

  const float footprint = pixel_size / CUSTOM_PUDDLE_SIZE;
  // The pixel's own slope only keeps the sides of steps and curbs dry.
  const float level = CUSTOM_PUDDLE_AMOUNT * smoothstep(0.15f, 0.7f, material.w) * smoothstep(0.8f, 0.9f, normal.y)
                      * (1.f - cover);
  float puddle = 0.f;
  if (level > 0.f && footprint < 2.f) {
    const float ground_height = GroundHeight(world.xz / CUSTOM_PUDDLE_SIZE, footprint);
    // Fades in with the first water: no wet joints on dry ground.
    const float water = level - DecodeParallax(g_GBuffer3T.Load(int3(pixel, 0)).z).height * CUSTOM_PARALLAX_HEIGHT
                                    * RELIEF_DEPTH * saturate(level * 4.f);
    if (water + ground_height > 1.f) {  // under water if it is level
      float flatness;
      if (!GroundFlatness(world, flatness)) {
        flatness = SlopeFlatness(normal.xz / normal.y);
      }
      puddle = smoothstep(0.f, 0.05f + footprint, water * flatness - 1.f + ground_height) * saturate(2.f - footprint)
               * (1.f - Submerged(world));
    }
  }

  if (puddle > 0.f && CUSTOM_PUDDLE_RIPPLES > 0.f) {
    const float2 slope = RainRipples(world.xz, pixel_size);
    u_ripples[pixel] = -slope * rsqrt(1.f + dot(slope, slope)) / RIPPLE_NORMAL;
  }

  const bool reflection_normal = HasReflectionNormal(material, g_GBuffer4T.Load(int3(pixel, 0)));
  u_mask[pixel] = float4(puddle, 1.f - (1.f - cover) * (1.f - puddle), (reflection_normal ? puddle : 0.f), material.w);
}
