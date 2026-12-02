// VFX particle (e.g. the Black Mage's fire orbs): color limit from vfx.hlsli instead of the
// per channel clamp. Alpha and the DoF mask (o1) keep the vanilla values.
#include "./vfx.hlsli"

cbuffer g_PS_InstanceExtraParameters : register(b0)
{

  struct
  {
    float FresnelAxisModifier;
    float CalculateColor;
    float CalculateAlpha;
    float ApplyToneMap;
    float BlendStateType;
    float3 Padding;
  } g_PS_InstanceExtraParameters : packoffset(c0);

}

cbuffer g_PS_DocumentParameters : register(b1)
{

  struct
  {
    float4 ScreenSize;
    float2 ScreenRealSize;
    float2 Padding;
    float4 ModulateColor;
    float4 FogParam;
    float4 CameraParam;
  } g_PS_DocumentParameters : packoffset(c0);

}

cbuffer g_ToneMapParameter : register(b2)
{
  float4 g_ToneMapParameter : packoffset(c0);
}

cbuffer g_PS_DofCocParam : register(b3)
{

  struct
  {
    float lutStartZ;
    float invRange;
    float2 padding;
  } g_PS_DofCocParam : packoffset(c0);

}

SamplerState g_SamplerColor1_S_s : register(s0);
SamplerState g_SamplerColor2_S_s : register(s1);
SamplerState g_SamplerDistortion_S_s : register(s2);
SamplerState g_ToneMapSampler_S_s : register(s3);
SamplerState g_DofLutSampler_S_s : register(s4);
Texture2D<float4> g_SamplerColor1_T : register(t0);
Texture2D<float4> g_SamplerColor2_T : register(t1);
Texture2D<float4> g_SamplerDistortion_T : register(t2);
Texture2D<float4> g_ToneMapSampler_T : register(t3);
Texture2D<float4> g_DofLutSampler_T : register(t4);


// 3Dmigoto declarations
#define cmp -


void main(
  float4 v0 : SV_POSITION0,
  float4 v1 : TEXCOORD0,
  float4 v2 : TEXCOORD1,
  float4 v3 : TEXCOORD2,
  float4 v4 : TEXCOORD3,
  float4 v5 : TEXCOORD4,
  out float4 o0 : SV_TARGET0,
  out float4 o1 : SV_TARGET1)
{
  float4 r0,r1,r2;
  uint4 bitmask, uiDest;
  float4 fDest;

  r0.xy = g_SamplerDistortion_T.Sample(g_SamplerDistortion_S_s, v3.xy).xy;
  r0.xyzw = float4(-0.5,-0.5,-0.5,-0.5) + r0.xyxy;
  r0.xyzw = v4.xxxx * r0.xyzw;
  r0.xyzw = r0.xyzw * v4.zzzz + v2.xyzw;
  r1.xyzw = g_SamplerColor1_T.Sample(g_SamplerColor1_S_s, r0.xy).xyzw;
  r0.xyzw = g_SamplerColor2_T.Sample(g_SamplerColor2_S_s, r0.zw).xyzw;
  r1.xyzw = float4(-1,-1,-1,-1) + r1.xyzw;
  // cbN[0].yyyz in the original: CalculateAlpha for w (3Dmigoto collapsed it to CalculateColor).
  r1.xyzw = float4(g_PS_InstanceExtraParameters.CalculateColor.xxx, g_PS_InstanceExtraParameters.CalculateAlpha) * r1.xyzw + float4(1,1,1,1);
  r0.xyzw = r1.xyzw * r0.xyzw;
  r0.xyzw = v1.xyzw * r0.xyzw;
  r0.xyzw = g_PS_DocumentParameters.ModulateColor.xyzw * r0.xyzw;
  r0.xyzw = max(float4(0,0,0,0), r0.xyzw);
  r1.w = saturate(r0.w);
  r2.x = -0.00392156886 + r1.w;
  r2.x = cmp(r2.x < 0);
  if (r2.x != 0) discard;
  r0.xyz = g_ToneMapParameter.www * r0.xyz;
  r2.x = g_ToneMapSampler_T.Sample(g_ToneMapSampler_S_s, float2(0.5,0.5)).x;
  r2.x = -1 + r2.x;
  r2.x = g_ToneMapParameter.x * r2.x + 1;
  r2.x = rsqrt(r2.x);
  r2.x = -1 + r2.x;
  r2.x = g_PS_InstanceExtraParameters.ApplyToneMap * r2.x + 1;
  r0.xyz = r2.xxx * r0.xyz;
  r2.xyz = LimitVfxColor(r0.xyz * r0.www);
  r1.xyz = saturate(r2.xyz);
  o0.xyzw = float4(r2.xyz, r1.w);
  r0.x = dot(r1.xyz, float3(0.298909992,0.586610019,0.114480004));
  r0.y = 1 + -r0.x;
  r0.z = cmp(g_PS_InstanceExtraParameters.BlendStateType < 0);
  r0.x = r0.z ? r0.y : r0.x;
  r0.y = -g_PS_InstanceExtraParameters.BlendStateType * g_PS_InstanceExtraParameters.BlendStateType + 1;
  r0.x = max(r0.x, r0.y);
  r0.x = r0.x + r0.x;
  r0.x = min(1, r0.x);
  o1.w = r1.w * r0.x;
  r0.x = -g_PS_DofCocParam.lutStartZ + v5.w;
  r0.x = g_PS_DofCocParam.invRange * r0.x;
  r0.y = 0.5;
  r0.x = g_DofLutSampler_T.Sample(g_DofLutSampler_S_s, r0.xy).x;
  o1.x = r0.x;
  o1.yz = float2(0,0);
  return;
}