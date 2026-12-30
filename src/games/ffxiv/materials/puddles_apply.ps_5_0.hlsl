// Rain puddles into the G-buffer (puddles.hpp sets the blending, nothing has to be read back): a level,
// smooth and darker surface, and no wetness left where the water is or a roof keeps the ground dry.
Texture2D<float4> g_MaskT : register(t0);  // puddles_mask

static const float WATER_DARKENING = 0.293f;  // of the albedo's square root: half the albedo

void main(float4 position : SV_Position,
          out float4 normal : SV_Target0,             // G-buffer 0: blended to the world's up by .w
          out float4 material : SV_Target1,           // G-buffer 1: .y roughness, .w wetness
          out float4 albedo : SV_Target2,             // G-buffer 2: scaled by 1 - .w
          out float4 reflection_normal : SV_Target3)  // G-buffer 4, where it holds one
{
  const float4 mask = g_MaskT.Load(int3(position.xy, 0));
  if (max(mask.x, mask.y) <= 0.f) discard;
  static const float3 UP = float3(0.5f, 1.f, 0.5f);
  normal = float4(UP, mask.x);
  material = float4(0.f, mask.x, 0.f, mask.y);
  albedo = float4(0.f, 0.f, 0.f, WATER_DARKENING * mask.x);
  reflection_normal = float4(UP, mask.z);
}
