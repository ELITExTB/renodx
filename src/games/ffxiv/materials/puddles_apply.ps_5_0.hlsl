// Rain puddles into the G-buffer (puddles.hpp sets the blending, nothing has to be read back): a level,
// smooth and darker surface with the rings of rain drops, and no wetness left where the water is or a roof keeps the ground dry.
#include "./puddles_common.hlsli"

Texture2D<float4> g_MaskT : register(t0);     // puddles_mask
Texture2D<float2> g_RipplesT : register(t1);  // puddles_mask

static const float WATER_DARKENING = 0.293f;  // of the albedo's square root: half the albedo

void main(float4 position : SV_Position,
          out float4 normal : SV_Target0,             // G-buffer 0: blended to the water's by .w
          out float4 material : SV_Target1,           // G-buffer 1: .y roughness, .w wetness
          out float4 albedo : SV_Target2,             // G-buffer 2: scaled by 1 - .w
          out float4 reflection_normal : SV_Target3)  // G-buffer 4, where it holds one
{
  const float4 mask = g_MaskT.Load(int3(position.xy, 0));
  if (max(mask.x, mask.y) <= 0.f) discard;
  const float2 ripples = g_RipplesT.Load(int3(position.xy, 0)) * RIPPLE_NORMAL;
  const float3 up = float3(ripples.x, sqrt(1.f - dot(ripples, ripples)), ripples.y) * 0.5f + 0.5f;
  normal = float4(up, mask.x);
  material = float4(0.f, mask.x, 0.f, mask.y);
  albedo = float4(0.f, 0.f, 0.f, WATER_DARKENING * mask.x);
  reflection_normal = float4(up, mask.z);
}
