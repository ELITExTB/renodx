// Screen space GI, added to the game's diffuse light buffer (g_SamplerLightDiffuse) right before
// the background composite multiplies it by the albedo (blend ONE + ONE; debug: replaces it).
// Upsamples the half res result with the four nearest texels, weighted by view distance.
#include "./gi_common.hlsli"

Texture2D<float4> gi : register(t0);             // half res, rgb light (strength applied), a = distance
Texture2D<float4> view_position : register(t1);  // the game's g_SamplerViewPosition

void main(float4 vpos : SV_Position, float2 texcoord : TEXCOORD0, out float4 output : SV_Target0) {
  const int2 pixel = int2(vpos.xy);
  const float view_distance = length(view_position.Load(int3(pixel, 0)).xyz);
  output = 0.f;
  if (view_distance <= 0.001f || view_distance >= GI_MAX_DISTANCE) return;

  uint2 size;
  gi.GetDimensions(size.x, size.y);
  // Half res texel t stands for full res pixel 2t + 1: bilinear position between the four around.
  const float2 position = (float2(pixel) - 1.f) * 0.5f;
  const int2 base = int2(floor(position));
  const float2 f = position - float2(base);
  float3 sum = 0.f;
  float total = 0.f;
  [unroll]
  for (int i = 0; i < 4; ++i) {
    const int2 offset = int2(i & 1, i >> 1);
    const int2 texel = clamp(base + offset, int2(0, 0), int2(size) - 1);
    const float4 value = gi.Load(int3(texel, 0));
    const float bilinear = (offset.x != 0 ? f.x : 1.f - f.x) * (offset.y != 0 ? f.y : 1.f - f.y);
    const float weight = (bilinear + 1e-3f) * exp(-abs(value.a - view_distance) / (0.03f * view_distance));
    sum += value.rgb * weight;
    total += weight;
  }
  output = float4(sum / max(total, 1e-5f), 1.f);
}
