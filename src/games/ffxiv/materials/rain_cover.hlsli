#ifndef SRC_GAMES_FFXIV_RAIN_COVER_HLSLI_
#define SRC_GAMES_FFXIV_RAIN_COVER_HLSLI_

// Roofs above the game's rain, splashes and snow (materials/rain/, materials/snow/; bound by puddles.hpp).
// The game's own test reads a roof map of 256x256 texels.
#define SCENE_CONSTANTS_REGISTER b12
#include "./puddles_camera.hlsli"
#include "./puddles_cover_map.hlsli"
#include "./rain_light.hlsli"

Texture2D<float4> g_PuddleMaskT : register(t25);  // puddles_mask
Texture2D<uint> g_GroundT : register(t26);        // puddles_ground
Texture3D<float4> g_RainLightT : register(t27);    // rain_light, unbound: no lamps
SamplerState g_RainLightS : register(s10);        // linear, clamp

static const float FLOOR_TOLERANCE = 0.5f;  // meters, further away the ground map holds another floor

// Height of the ground above (below: negative) a point; false: not in the map (never on screen, too steep).
bool GroundHeight(float3 world, out float height) {
  const int2 cell = int2(floor(world.xz / GROUND_CELL));
  return DecodeGround(g_GroundT.Load(int3(WorldMapTexel(cell), 0)), GroundTile(cell), world.y, height);
}

// position: SV_Position of the drop.
float RainCover(float3 position) {
  const float3 world = WorldPosition(ViewPosition(position.xy, position.z));
  float ground;
  if (!GroundHeight(world, ground) || ground > FLOOR_TOLERANCE) {
    // Not known, or that of a bridge above the drop: whatever is a meter above it is a roof. Not less, or
    // steep slopes cover themselves.
    ground = -COVER_MIN_HEIGHT;
  }
  return Cover(world, max(-ground, 0.f), float3(g_camera[3].w, g_camera[4].w, g_camera[5].w));
}

// Adds the lamps' light to the game's color of a drop, splash or flake: the scene holds square roots of colors.
float3 LitRain(float3 color, float3 position) {
  const float depth = -ViewPosition(position.xy, position.z).z;
  const float3 light = g_RainLightT.SampleLevel(
      g_RainLightS, float3(position.xy * g_ScreenParameter[1].zw, RainLightSlice(max(depth, RAIN_LIGHT_NEAR))), 0.f).rgb;
  return sqrt(color * color + light);
}

// Splashes also end on the puddles, which have the rings of their own drops.
float SplashCover(float3 position) {
  const float cover = RainCover(position);
  if (CUSTOM_PUDDLE_RIPPLES == 0.f) return cover;

  // The puddle straight below: the pixel itself shows the ground behind a spray that stands up.
  float3 world = WorldPosition(ViewPosition(position.xy, position.z));
  float ground;
  if (GroundHeight(world, ground) && ground < 0.f && ground > -FLOOR_TOLERANCE) {
    world.y += ground;
  }
  const float3 clip = ClipPosition(world - float3(g_camera[3].w, g_camera[4].w, g_camera[5].w));
  const float2 size = g_ScreenParameter[1].xy;
  // Below the picture: its edge is the best guess.
  const float2 pixel = clamp((clip.xy / max(clip.z, 1e-5f) * float2(0.5f, -0.5f) + 0.5f) * size, 0.f, size - 1.f);
  return 1.f - (1.f - cover) * (1.f - g_PuddleMaskT.Load(int3(pixel, 0)).x);
}

#endif  // SRC_GAMES_FFXIV_RAIN_COVER_HLSLI_
