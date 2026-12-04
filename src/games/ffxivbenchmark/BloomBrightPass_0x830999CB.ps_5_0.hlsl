// Bloom bright pass (based on jann-hann's FFXIV bloom work). Benchmark (7.0) version of the game's
// 0xD31DE90F: the same, but without the sqrt encode (the bloom chain works on linear values).
// Vanilla: content mask from the geometry buffer, hard step on the mean.
// RenoDX: optional threshold lift and soft knee. Lift 0 + knee 0 = vanilla, bit for bit.
#include "./shared.h"

cbuffer cBrightPassParam : register(b0) {
  float4 cBrightPassParam : packoffset(c0);
}

SamplerState sInputS_s : register(s0);
SamplerState sGeometryS_s : register(s1);
Texture2D<float4> sInputT : register(t0);
Texture2D<float4> sGeometryT : register(t1);

void main(
    float4 v0 : SV_POSITION0,
    float2 v1 : TEXCOORD0,
    out float4 o0 : SV_TARGET0) {
  float4 geo = sGeometryT.Sample(sGeometryS_s, v1.xy);
  float geo_factor = 1.f - 1.f / (dot(geo.xy, float2(6502.5f, 25.5f)) + 2.f);
  float z_factor = 1.f - geo.w * geo.w;

  float4 scene = sInputT.Sample(sInputS_s, v1.xy);
  float3 masked = scene.rgb * scene.a * geo_factor * z_factor;
  o0.w = scene.a;

  float luma = dot(masked, 1.f / 3.f);
  float threshold = cBrightPassParam.x + CUSTOM_BLOOM_THRESHOLD;
  // Raising the threshold widens the soft band automatically (no flicker at the edge).
  float knee = max(CUSTOM_BLOOM_KNEE, CUSTOM_BLOOM_THRESHOLD * 0.5f);

  float mask;
  if (knee <= 0.f) {
    mask = (luma >= threshold) ? 1.f : 0.f;  // vanilla
  } else {
    float t = saturate((luma - threshold + knee) / (2.f * knee));
    mask = t * t * (3.f - 2.f * t);
  }
  o0.rgb = masked * mask;
}
