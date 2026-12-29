// Screen space GI, added to the game's diffuse light buffer (g_SamplerLightDiffuse) right before
// the background composite multiplies it by the albedo (blend ONE + ONE).
// Upsamples the half res result with the four nearest texels, weighted by view distance and
// normal; where none of them matches (thin foreground edges) the closest in distance is used.
#include "./gi_common.hlsli"

Texture2D<float4> gi : register(t0);             // half res, rgb light (strength applied), a = distance
Texture2D<float4> view_position : register(t1);  // the game's g_SamplerViewPosition
Texture2D<uint4> geometry : register(t2);        // gi_prepass: view position (float bits), packed normal
Texture2D<float4> gbuffer : register(t3);        // the game's G-buffer 0: world normal + 0.5

void main(float4 vpos : SV_Position, float2 texcoord : TEXCOORD0, out float4 output : SV_Target0) {
  const int2 pixel = int2(vpos.xy);
  const float view_distance = length(view_position.Load(int3(pixel, 0)).xyz);
  // Sky: nothing to add, skip the blend.
  if (view_distance <= 0.001f || view_distance >= GI_MAX_DISTANCE) discard;
  const float3 normal = GiViewNormal(gbuffer.Load(int3(pixel, 0)));

  uint2 size;
  gi.GetDimensions(size.x, size.y);
  // Half res texel t stands for full res pixel 2t + 1: bilinear position between the four around.
  const float2 position = (float2(pixel) - 1.f) * 0.5f;
  const int2 base = int2(floor(position));
  const float2 f = position - float2(base);
  float3 sum = 0.f;
  float total = 0.f;
  float3 closest = 0.f;
  float closest_difference = 1e30f;
  [unroll]
  for (int i = 0; i < 4; ++i) {
    const int2 offset = int2(i & 1, i >> 1);
    const int2 texel = clamp(base + offset, int2(0, 0), int2(size) - 1);
    const float4 value = gi.Load(int3(texel, 0));
    // Sky texels (alpha 0) carry no light and must not win the closest fallback.
    if (value.a <= 0.f || value.a >= GI_MAX_DISTANCE) continue;
    const float difference = abs(value.a - view_distance);
    if (difference < closest_difference) {
      closest_difference = difference;
      closest = value.rgb;
    }
    float normal_weight = saturate(dot(normal, GiUnpackNormal(geometry.Load(int3(texel, 0)).w)));
    normal_weight *= normal_weight;
    normal_weight *= normal_weight;
    const float bilinear = (offset.x != 0 ? f.x : 1.f - f.x) * (offset.y != 0 ? f.y : 1.f - f.y);
    const float weight = (bilinear + 1e-3f) * exp(-difference / (0.03f * view_distance)) * (normal_weight + 1e-3f);
    sum += value.rgb * weight;
    total += weight;
  }
  // A thin object in front of the half res texels (e.g. a railing before a wall) must not take the
  // wall's bounce light: faded out with the closest tap's relative depth difference (full up to
  // 10 %, none from 30 %), for the weighted sum as well (it normalizes tiny weights back to full
  // until the total falls below 1e-4, at about 28 % with matching normals) as for the closest tap
  // where no tap fits at all. Within 10 % it is 1: unchanged.
  const float fallback = saturate((0.3f - closest_difference / view_distance) / 0.2f);
  output = float4((total > 1e-4f ? sum / total : closest) * fallback, 1.f);
}
