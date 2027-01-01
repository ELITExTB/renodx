// Light of the game's lamps in the air, for the rain and snow (rain_light.hpp, rain_light.hlsli). Without shadows:
// only the lamps' range and the boxes they are clipped to keep the light out of other rooms.
#include "../shared.h"

#define SCENE_CONSTANTS_REGISTER b0
#include "./puddles_camera.hlsli"
#include "./rain_light.hlsli"

static const uint LAMP_ROWS = 16u;  // of g_LightParam, LAMP_BYTES in rain_light.hpp

// scripts/generate_lamp_shapes.py
static const uint FORM_SPOT = 1u;
static const uint FORM_SPOT_SOFT = 2u;
static const uint FORM_TUBE = 3u;
static const uint FORM_AREA = 4u;

cbuffer SceneScale : register(b1) {
  float4 g_misc2;  // .x: the scene holds sqrt(color) * this
}

StructuredBuffer<float4> g_Lamps : register(t0);
StructuredBuffer<uint> g_Shapes : register(t1);
RWTexture3D<float4> g_LightU : register(u0);

// Drops and flakes bend most of the light only a little: brightest with the lamp behind them.
// 1 = as from a white surface.
static const float FORWARD = 0.6f;  // Henyey-Greenstein's g
static const float FORWARD_SHARE = 0.5f;

// view: place in the air. All of g_LightParam is in view space.
float3 LampLight(uint lamp, float3 view) {
  const uint first = lamp * LAMP_ROWS;
  const uint shape = g_Shapes[lamp];
  const uint form = (shape >> 2u) & 7u;
  const float3 position = g_Lamps[first].xyz;
  const float3 direction = g_Lamps[first + 1u].xyz;
  const float4 attenuation = g_Lamps[first + 4u];
  const float3 clip_min = g_Lamps[first + 5u].xyz;
  const float4 place = float4(view, 1.f);

  float3 from_lamp;  // the way of the light
  float square;      // of the distance
  float light = 1.f;
  [branch]
  if (form == FORM_AREA) {
    // Parallel light from a rectangle.
    const float3 local = float3(dot(g_Lamps[first + 10u], place), dot(g_Lamps[first + 11u], place),
                                dot(g_Lamps[first + 12u], place));
    const float3 ray = g_Lamps[first + 9u].xyz;
    const float3 way = ray * (-local.z / ray.z);
    square = dot(way, way);
    if (local.z < 0.f || square > clip_min.z * clip_min.z) return 0.f;
    const float2 edge = saturate(g_Lamps[first + 7u].xy
                                 * (0.5f - abs((way.xy + local.xy) * g_Lamps[first + 8u].xy)));
    light = min(edge.x, edge.y);
    light *= light;
    from_lamp = direction;
  } else {
    from_lamp = view - position;
    if (form == FORM_TUBE) {
      from_lamp -= direction * saturate(dot(direction, from_lamp) * attenuation.x);
    }
    square = max(dot(from_lamp, from_lamp), 1e-4f);
    from_lamp *= rsqrt(square);
    if (form == FORM_SPOT || form == FORM_SPOT_SOFT) {
      const float angle = dot(from_lamp, direction) - attenuation.y;
      if (angle <= 0.f) return 0.f;
      if (form == FORM_SPOT_SOFT) light = saturate(angle / (attenuation.x - attenuation.y));
    }
  }

  // The game reads the fade to the end of the range from a texture.
  const float range = square * attenuation.z;
  if (range >= 1.f) return 0.f;
  square = max(square, 1e-4f);
  light *= (1.f - range * range) * (1.f - range * range);
  light *= saturate(attenuation.w * pow(square, -0.5f * float((shape & 3u) + 1u)));

  if ((shape & 32u) != 0u) {
    const float3 local = float3(dot(g_Lamps[first + 13u], place), dot(g_Lamps[first + 14u], place),
                                dot(g_Lamps[first + 15u], place));
    if (any(local < clip_min) || any(local > g_Lamps[first + 6u].xyz)) return 0.f;
  }

  const float cosine = dot(from_lamp, -normalize(view));
  const float forward = (1.f - FORWARD * FORWARD)
                        * pow(max(1.f + FORWARD * FORWARD - 2.f * FORWARD * cosine, 1e-4f), -1.5f);
  return g_Lamps[first + 2u].rgb * (light * lerp(1.f, forward, FORWARD_SHARE));
}

// CUSTOM_PASS_0: strength, CUSTOM_PASS_1: number of lamps.
[numthreads(4, 4, 64)]
void main(uint3 id : SV_DispatchThreadID) {
  uint3 size;
  g_LightU.GetDimensions(size.x, size.y, size.z);
  const float3 cell = (float3(id) + 0.5f) / float3(size);
  const float3 ray = ViewPosition(cell.xy * g_ScreenParameter[1].xy, 0.5f);
  const float3 view = ray * (RainLightDepth(cell.z) / -ray.z);

  float3 light = 0.f;
  const uint count = uint(CUSTOM_PASS_1);
  for (uint lamp = 0u; lamp < count; ++lamp) {
    light += LampLight(lamp, view);
  }
  g_LightU[id] = float4(light * (CUSTOM_PASS_0 * g_misc2.x * g_misc2.x), 1.f);
}
