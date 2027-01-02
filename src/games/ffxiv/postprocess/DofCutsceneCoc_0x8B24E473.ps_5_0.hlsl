// The cutscenes' color with the blur strength in the alpha (0.5 sharp), the first pass of their depth of field.
// Change: the strength of every pixel from its own depth. The game reads a half res view depth (0x56524F7F), its edges
// had steps of two pixels around everything sharp.
cbuffer cDynamicViewportResolutionParam : register(b0) {
  float4 cDynamicViewportResolutionParam[2] : packoffset(c0);
}

cbuffer cWeightSamplingParam : register(b1) {
  float3 cWeightSamplingParam : packoffset(c0);
}

SamplerState sInput_S : register(s0);
SamplerState sWeight_S : register(s2);
Texture2D<float4> sInput_T : register(t0);
Texture2D<float4> sWeight_T : register(t2);  // strength by the logarithm of the distance
Texture2D<float> t_depth : register(t20);    // the scene's with water, hair and glass, full res
StructuredBuffer<float4> t_view_depth_factor : register(t21);  // cViewDepthFactor of 0x56524F7F

static const float MAX_VIEW_DEPTH = 6528.f;  // the most the game's two 8 bit channels hold

float4 main(float4 position : SV_POSITION0, float2 texcoord : TEXCOORD0) : SV_TARGET0 {
  const float2 uv = min(saturate(texcoord) * cDynamicViewportResolutionParam[0].xy, cDynamicViewportResolutionParam[0].zw);
  const float4 color = sInput_T.Sample(sInput_S, uv);
  const float2 factor = t_view_depth_factor[0].xy;
  const float view_depth = min(1.f / (t_depth.Load(int3(position.xy, 0)) * factor.y + factor.x), MAX_VIEW_DEPTH);
  const float weight_position = log(view_depth * cWeightSamplingParam.z) * cWeightSamplingParam.x + cWeightSamplingParam.y;
  const float strength = sWeight_T.Sample(sWeight_S, float2(weight_position, 0.5f)).w;
  return float4(color.rgb, lerp(strength, 0.5f, color.a));
}
