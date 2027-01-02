// Water reflection mix (hand ported from the disassembly): the trace (water_reflection_trace.hlsli; at half resolution
// the game has blurred it once, at full resolution it is the trace itself) over its blurred copy, into the reflection map the water surface
// shaders read. Vanilla shows the blur alone below confidence 0.4 and still 40 % blur at full
// confidence, so the water mostly showed contourless smears. Water Reflection Sharpness blends
// towards the sharp trace: blur only where the trace is unsure (confidence below 0.25), fully sharp
// from 0.75. 0 = vanilla.
#include "../shared.h"

cbuffer g_ReflectionParameter : register(b2) {
  float4 g_ReflectionParameter[8] : packoffset(c0);  // 7: dynamic resolution scale
}

SamplerState g_SamplerReflection_s : register(s0);
SamplerState g_SamplerReflectionBlur_s : register(s1);
Texture2D<float4> g_SamplerReflection : register(t0);
Texture2D<float4> g_SamplerReflectionBlur : register(t1);

void main(
    float4 v0 : SV_POSITION0,
    float4 v1 : TEXCOORD0,
    out float4 o0 : SV_TARGET0) {
  float2 uv = saturate(v1.xy) * g_ReflectionParameter[7].xy;
  float4 sharp = g_SamplerReflection.Sample(g_SamplerReflection_s, uv);
  float4 blur = g_SamplerReflectionBlur.Sample(g_SamplerReflectionBlur_s, uv);
  float sharpness = CUSTOM_WATER_REFLECTION_SHARPNESS;
  float weight = lerp(saturate(sharp.a - 0.4f), saturate(sharp.a * 2.f - 0.5f), sharpness);
  o0.rgb = lerp(blur.rgb, sharp.rgb, weight);
  // Vanilla keeps the blurred confidence; the sharp color goes with its own.
  o0.a = lerp(blur.a, sharp.a, weight * sharpness);
}
