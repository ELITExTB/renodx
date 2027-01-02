// Light shafts, first pass: adds the game's sun shadow volume up along the view. Every cell gets the share of the
// light that the lit air between the camera and the cell scatters, for a phase function of 1.

#include "../shared.h"
#include "./light_shafts_common.hlsli"

Texture3D<float> g_Visibility : register(t0);  // the game's volume, 1 = lit
StructuredBuffer<float4> g_Constants : register(t1);
RWTexture3D<float> g_Scattered : register(u0);

// Share of the light scattered per meter in clear air, and the most the game's height fog adds to it.
static const float CLEAR_AIR = 0.002f;
static const float MAX_FOG = 0.005f;

// The game's height fog (Fog_0x57A9C406): two layers, exp2(-density * length) is what they let through.
float FogScattering(float height) {
  const float2 layers =
      exp2(-0.545968354f * max(float2(cExpHeightFogParam[0].y, cExpHeightFogParam[1].y), 1e-4f)
           * (height - float2(cExpHeightFogParam[0].w, cExpHeightFogParam[1].w)));
  const float density = dot(layers, float2(cExpHeightFogParam[0].z, cExpHeightFogParam[1].z));
  return clamp(density * log(2.f) * saturate(cExpHeightFogParam[2].x), 0.f, MAX_FOG);
}

[numthreads(8, 8, 1)]
void main(uint2 cell : SV_DispatchThreadID) {
  uint3 size;
  g_Visibility.GetDimensions(size.x, size.y, size.z);
  if (any(cell >= size.xy)) return;
  const float3 ray = ShaftRay((float2(cell) + 0.5f) / float2(size.xy));
  const float meters = length(ray);
  const float reach = 1.f / max(g_Constants[SHAFT_VOLUME].w, 1e-6f);

  float scattered = 0.f;
  float transmittance = 1.f;
  float previous_distance = 0.f;
  float previous_lit = g_Visibility[uint3(cell, 0u)];
  for (uint slice = 0u; slice < size.z; ++slice) {
    const float depth = (float(slice) + 0.5f) / float(size.z);
    const float view_distance = SHAFT_START + depth * depth * reach;
    const float lit = g_Visibility[uint3(cell, slice)];
    const float middle = 0.5f * (previous_distance + view_distance);
    // The game's height fog only starts at a distance ([0].x): 300 m in clear weather, 20 to 50 m in fog and rain.
    const float2 in_fog = max(float2(previous_distance, view_distance) * meters - cExpHeightFogParam[0].x, 0.f);
    const float passed = exp(-CLEAR_AIR * (view_distance - previous_distance) * meters
                             - FogScattering(cFogParam[4].y + ray.y * middle) * (in_fog.y - in_fog.x));
    scattered += transmittance * (1.f - passed) * 0.5f * (previous_lit + lit);
    transmittance *= passed;
    g_Scattered[uint3(cell, slice)] = scattered * CUSTOM_PASS_0;  // Light Shafts, 1 = all of it
    previous_distance = view_distance;
    previous_lit = lit;
  }
}
