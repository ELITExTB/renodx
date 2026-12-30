// Snow cover into the G-buffer (puddles.hpp sets the blending: by .w): white, rough and without the relief
// below it.
Texture2D<float4> g_SnowT : register(t0);  // snow_mask

static const float3 SNOW_COLOR = float3(0.86f, 0.875f, 0.9f);  // square root of the albedo, as G-buffer 2
static const float SNOW_SPECULAR = 0.4f;                       // G-buffer 1 .x, 1 would be a colored one
static const float SNOW_ROUGHNESS = 0.8f;

void main(float4 position : SV_Position,
          out float4 normal : SV_Target0,             // G-buffer 0
          out float4 material : SV_Target1,           // G-buffer 1: specular, roughness, metal; .w scales the wetness
          out float4 albedo : SV_Target2,             // G-buffer 2
          out float4 reflection_normal : SV_Target3)  // G-buffer 4; .w scales an emissive
{
  const float4 snow = g_SnowT.Load(int3(position.xy, 0));
  if (snow.w <= 0.f) discard;
  const float2 slope = snow.xy * 2.f - 1.f;
  const float3 encoded = float3(slope.x, sqrt(saturate(1.f - dot(slope, slope))), slope.y) * 0.5f + 0.5f;
  normal = float4(encoded, snow.w);
  material = float4(SNOW_SPECULAR, SNOW_ROUGHNESS, 0.f, snow.w);
  albedo = float4(SNOW_COLOR, snow.w);
  reflection_normal = float4(encoded, snow.z);
}
