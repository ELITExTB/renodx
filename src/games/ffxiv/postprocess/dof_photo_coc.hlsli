// The group pose's color and blur strength per pixel, the first pass of its depth of field. Changes: the color isn't
// cut at 10 (the discs keep the light of lamps and the sun), and the cutscene bars' place keeps its own strength (the game
// takes it for the closest, its blur got into the picture).
// DOF_RANGES: near and far ranges in meters, else from the camera's lens (also with the group pose's manual focus).
cbuffer cDynamicViewportResolutionParam : register(b0) {
  float4 cDynamicViewportResolutionParam[2] : packoffset(c0);
}

cbuffer cWeightSamplingParam : register(b1) {
  float4 cocParam;
  float projToView43;
  float projToView34;
}

SamplerState sInput_S : register(s0);
SamplerState sDepth_S : register(s1);
SamplerState sEffectParamTex_S : register(s2);
Texture2D<float4> sInput_T : register(t0);
Texture2D<float4> sDepth_T : register(t1);
Texture2D<float4> sEffectParamTex_T : register(t2);  // glass and effects: strength, coverage

static const float MAX_COLOR = 32768.f;  // half floats

float4 main(float4 position : SV_POSITION0, float2 texcoord : TEXCOORD0) : SV_TARGET0 {
  const float2 uv = min(saturate(texcoord) * cDynamicViewportResolutionParam[0].xy, cDynamicViewportResolutionParam[0].zw);
  const float depth = projToView43 / (max(sDepth_T.Sample(sDepth_S, uv).x, 1e-8f) * projToView34);
  const float2 effect = sEffectParamTex_T.Sample(sEffectParamTex_S, uv).xw;
#ifdef DOF_RANGES
  const float2 near_far = saturate((depth - cocParam.xy) * cocParam.zw);
  const float coverage = effect.y;
  float strength = (near_far.y < near_far.x ? -near_far.x : near_far.y);
#else
  const float blur = max(abs(depth - cocParam.x) / depth * cocParam.y - 1.f, 0.f) * cocParam.z;
  const float coverage = effect.y * effect.y;
  float strength = (depth < cocParam.x ? -blur : blur);
#endif
  strength = lerp(strength, min(strength, effect.x * 2.f - 1.f), coverage);
  return float4(clamp(sInput_T.Sample(sInput_S, uv).rgb, 0.f, MAX_COLOR), strength);
}
