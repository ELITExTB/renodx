// Sky visibility (G-buffer 3 .z), faded in with the view distance, into the sun shadow mask's target.
// Rebuilt from the disassembly; only the decoding of .z is new: the parallax materials keep their sun
// shadows in it (materials/parallax_shadow.hlsli). Replaced only while those are on.
#include "../materials/parallax_shadow.hlsli"

cbuffer g_CommonParameter : register(b0) {
  struct {
    float4 m_RenderTarget;
    float4 m_Viewport;
    float4 m_Misc;
    float4 m_Misc2;
  } g_CommonParameter : packoffset(c0);
}

cbuffer g_WetnessParameter : register(b1) {
  float4 g_WetnessParameter[2] : packoffset(c0);
}

SamplerState g_SamplerViewPosition_S_s : register(s1);
Texture2D<float4> g_SamplerGBuffer3_T : register(t0);
Texture2D<float4> g_SamplerViewPosition_T : register(t1);

void main(float4 v0 : SV_POSITION0, out float4 o0 : SV_TARGET0) {
  const float2 uv = v0.xy * g_CommonParameter.m_RenderTarget.xy + g_CommonParameter.m_RenderTarget.zw;
  const float view_z = g_SamplerViewPosition_T.Sample(g_SamplerViewPosition_S_s, uv).z;
  float2 size;
  g_SamplerGBuffer3_T.GetDimensions(size.x, size.y);
  const float sky_visibility = DecodeParallaxShadow(g_SamplerGBuffer3_T.Load(int3(uv * size, 0)).z).x;
  const float fade_distance = g_WetnessParameter[0].w;
  const float fade = (fade_distance < view_z ? saturate(view_z / fade_distance) : 1.f);
  o0 = float4((fade * fade * (sky_visibility - 1.f) + 1.f).xxx, 1.f);
}
