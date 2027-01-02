// Water reflection mask (hand ported from the disassembly): marks the visible water in the stencil, the trace runs
// only there. Vanilla also leaves out the water whose reflection goes back towards the camera, seen from above that is
// a circle: nothing on screen can be hit from there. Here it stays in, the trace puts the sky there (Water Sky; the
// game's own shader runs without it).
cbuffer g_CameraParameter : register(b0) {
  float4 g_CameraParameter[18] : packoffset(c0);  // 14..17 inverse projection
}

cbuffer g_ReflectionParameter : register(b2) {
  float4 g_ReflectionParameter[8] : packoffset(c0);  // 2.zw pixel offset, 7: dynamic resolution scale
}

SamplerState g_SamplerHierarchicalZ_s : register(s0);
Texture2D<float4> g_SamplerHierarchicalZ : register(t0);

void main(
    float4 v0 : SV_POSITION0,
    float4 v1 : TEXCOORD0,
    float3 v2 : TEXCOORD1,
    float3 v3 : TEXCOORD2,
    out float4 o0 : SV_TARGET0) {
  float2 clip = v1.xy / v1.w;
  float2 uv = saturate(clip * float2(0.5f, -0.5f) + g_ReflectionParameter[2].zw + 0.5f) * g_ReflectionParameter[7].xy;
  float4 scene = float4(clip, g_SamplerHierarchicalZ.SampleLevel(g_SamplerHierarchicalZ_s, uv, 0.f).x, 1.f);
  if (v3.z < dot(g_CameraParameter[16], scene) / dot(g_CameraParameter[17], scene)) discard;
  o0 = 1.f;
}
