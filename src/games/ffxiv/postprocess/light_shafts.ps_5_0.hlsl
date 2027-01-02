// Light shafts, second pass: over the scene right behind the game's fog, whose constants, depth and point sampler
// are still bound. The light is added to the scene's linear colors.

#include "./light_shafts_common.hlsli"

cbuffer cDynamicViewportResolutionParam : register(b0) {
  float4 cDynamicViewportResolutionParam[2] : packoffset(c0);
}

SamplerState sDepth_s : register(s0);
SamplerState g_LinearClamp : register(s4);
Texture2D<float4> sDepth : register(t0);
Texture2D<float4> g_Scene : register(t4);  // copy of the scene; unbound (Debug View): only the light
Texture3D<float> g_Scattered : register(t5);
StructuredBuffer<float4> g_Constants : register(t6);

static const float PI = 3.14159265f;
static const float FORWARD = 0.6f;  // Henyey-Greenstein: how much of the light keeps its direction

float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target0 {
  const float3 light_direction = float3(
      dot(g_Constants[SHAFT_INVERSE_VIEW].xyz, g_Constants[SHAFT_LIGHT_DIRECTION].xyz),
      dot(g_Constants[SHAFT_INVERSE_VIEW + 1u].xyz, g_Constants[SHAFT_LIGHT_DIRECTION].xyz),
      dot(g_Constants[SHAFT_INVERSE_VIEW + 2u].xyz, g_Constants[SHAFT_LIGHT_DIRECTION].xyz));
  const float cosine = dot(normalize(ShaftRay(uv)), light_direction);
  const float phase = (1.f - FORWARD * FORWARD)
                      / (4.f * PI * pow(max(1.f + FORWARD * FORWARD - 2.f * FORWARD * cosine, 1e-4f), 1.5f));

  const float view_distance = ShaftViewDistance(
      sDepth.SampleLevel(sDepth_s, cDynamicViewportResolutionParam[0].xy * uv, 0.f).x);
  const float slice = sqrt(saturate((view_distance - SHAFT_START) * g_Constants[SHAFT_VOLUME].w));
  // The first slice holds all the light up to its distance, closer surfaces get their share.
  const float scattered = g_Scattered.SampleLevel(g_LinearClamp, float3(uv, slice), 0.f)
                          * saturate(view_distance / SHAFT_START);
  // The light's color is what a white surface facing it shows: its irradiance divided by pi.
  const float3 light = g_Constants[SHAFT_LIGHT_COLOR].xyz * (PI * phase * scattered);

  const float scale = g_Constants[SHAFT_SCENE_SCALE].x;
  const float3 scene = g_Scene.Load(int3(position.xy, 0)).xyz;
  return float4(sqrt(max(scene * abs(scene) + max(light, 0.f) * (scale * scale), 0.f)), 1.f);
}
