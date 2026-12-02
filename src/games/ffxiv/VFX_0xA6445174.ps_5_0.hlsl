// VFX particle (e.g. the Black Mage's fire orbs): color limit from vfx.hlsli instead of the
// per channel clamp. Alpha and the DoF mask (o1) keep the vanilla values.
#include "./vfx.hlsli"

cbuffer g_PS_ViewProjectionInverseMatrix : register(b0)
{
  row_major float4x4 g_PS_ViewProjectionInverseMatrix : packoffset(c0);
}

cbuffer g_PS_InstanceExtraParameters : register(b1)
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

cbuffer g_PS_DocumentParameters : register(b2)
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

cbuffer g_ToneMapParameter : register(b3)
{
  float4 g_ToneMapParameter : packoffset(c0);
}

cbuffer g_PS_DofCocParam : register(b4)
{

  struct
  {
    float lutStartZ;
    float invRange;
    float2 padding;
  } g_PS_DofCocParam : packoffset(c0);

}

SamplerState g_SamplerColor1_S_s : register(s0);
SamplerState g_SamplerDepth_S_s : register(s1);
SamplerState g_ToneMapSampler_S_s : register(s2);
SamplerState g_DofLutSampler_S_s : register(s3);
Texture2D<float4> g_SamplerColor1_T : register(t0);
Texture2D<float4> g_SamplerDepth_T : register(t1);
Texture2D<float4> g_ToneMapSampler_T : register(t2);
Texture2D<float4> g_DofLutSampler_T : register(t3);


// 3Dmigoto declarations
#define cmp -


void main(
  float4 v0 : SV_POSITION0,
  float4 v1 : TEXCOORD0,
  float2 v2 : TEXCOORD1,  // xy only in the original signature (register 2); float4 breaks the linkage
  float4 v3 : TEXCOORD2,
  float4 v4 : TEXCOORD7,
  out float4 o0 : SV_TARGET0,
  out float4 o1 : SV_TARGET1)
{
  float4 r0,r1,r2;
  uint4 bitmask, uiDest;
  float4 fDest;

  r0.xy = v0.xy / g_PS_DocumentParameters.ScreenSize.xy;
  r0.xy = r0.xy * float2(2,-2) + float2(-1,1);
  r1.xyzw = g_PS_ViewProjectionInverseMatrix._m10_m11_m12_m13 * r0.yyyy;
  r0.xyzw = r0.xxxx * g_PS_ViewProjectionInverseMatrix._m00_m01_m02_m03 + r1.xyzw;
  r1.xy = v0.xy / g_PS_DocumentParameters.ScreenRealSize.xy;
  r1.x = g_SamplerDepth_T.Sample(g_SamplerDepth_S_s, r1.xy).x;
  r0.xyzw = r1.xxxx * g_PS_ViewProjectionInverseMatrix._m20_m21_m22_m23 + r0.xyzw;
  r0.xyzw = g_PS_ViewProjectionInverseMatrix._m30_m31_m32_m33 + r0.xyzw;
  r0.xyz = r0.xyz / r0.www;
  r1.xyzw = v4.xyzw / v4.wwww;
  r2.xyzw = g_PS_ViewProjectionInverseMatrix._m10_m11_m12_m13 * r1.yyyy;
  r2.xyzw = r1.xxxx * g_PS_ViewProjectionInverseMatrix._m00_m01_m02_m03 + r2.xyzw;
  r2.xyzw = r1.zzzz * g_PS_ViewProjectionInverseMatrix._m20_m21_m22_m23 + r2.xyzw;
  r1.xyzw = r1.wwww * g_PS_ViewProjectionInverseMatrix._m30_m31_m32_m33 + r2.xyzw;
  r1.xyz = r1.xyz / r1.www;
  r0.xyz = -r1.xyz + r0.xyz;
  r0.x = dot(r0.xyz, r0.xyz);
  r0.x = sqrt(r0.x);
  r0.x = r0.x / g_PS_DocumentParameters.ScreenSize.w;
  r0.x = min(1, r0.x);
  r0.x = r0.x * r0.x;
  r1.xyzw = g_SamplerColor1_T.Sample(g_SamplerColor1_S_s, v2.xy).xyzw;
  r1.xyzw = float4(-1,-1,-1,-1) + r1.xyzw;
  // cbN[0].yyyz in the original: CalculateAlpha for w (3Dmigoto collapsed it to CalculateColor).
  r1.xyzw = float4(g_PS_InstanceExtraParameters.CalculateColor.xxx, g_PS_InstanceExtraParameters.CalculateAlpha) * r1.xyzw + float4(1,1,1,1);
  r1.xyzw = max(float4(0,0,0,0), r1.xyzw);
  r1.xyzw = v1.xyzw * r1.xyzw;
  r1.xyzw = g_PS_DocumentParameters.ModulateColor.xyzw * r1.xyzw;
  r0.w = r1.w * r0.x;
  r1.xyz = g_ToneMapParameter.www * r1.xyz;
  r1.w = g_ToneMapSampler_T.Sample(g_ToneMapSampler_S_s, float2(0.5,0.5)).x;
  r1.w = -1 + r1.w;
  r1.w = g_ToneMapParameter.x * r1.w + 1;
  r1.w = rsqrt(r1.w);
  r1.w = -1 + r1.w;
  r1.w = g_PS_InstanceExtraParameters.ApplyToneMap * r1.w + 1;
  r1.xyz = r1.xyz * r1.www;
  r0.xyz = r1.xyz * r0.www;
  r2.xyz = LimitVfxColor(r0.xyz);
  r0.xyzw = saturate(r0.xyzw);
  r1.x = -0.00392156886 + r0.w;
  r1.x = cmp(r1.x < 0);
  if (r1.x != 0) discard;
  o0.xyzw = float4(r2.xyz, r0.w);
  r0.x = dot(r0.xyz, float3(0.298909992,0.586610019,0.114480004));
  r0.y = 1 + -r0.x;
  r0.z = cmp(g_PS_InstanceExtraParameters.BlendStateType < 0);
  r0.x = r0.z ? r0.y : r0.x;
  r0.y = -g_PS_InstanceExtraParameters.BlendStateType * g_PS_InstanceExtraParameters.BlendStateType + 1;
  r0.x = max(r0.x, r0.y);
  r0.x = r0.x + r0.x;
  r0.x = min(1, r0.x);
  o1.w = r0.w * r0.x;
  r0.x = -g_PS_DofCocParam.lutStartZ + v3.w;
  r0.x = g_PS_DofCocParam.invRange * r0.x;
  r0.y = 0.5;
  r0.x = g_DofLutSampler_T.Sample(g_DofLutSampler_S_s, r0.xy).x;
  o1.x = r0.x;
  o1.yz = float2(0,0);
  return;
}