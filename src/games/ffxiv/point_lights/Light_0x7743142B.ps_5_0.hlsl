// Light pre-pass light (point/spot), generated from the 3Dmigoto decompile.
// Only used when a diffuse BRDF other than Lambert is selected (otherwise the original shader runs):
// the diffuse output is scaled by BRDF / Lambert, see point_light_common.hlsli.
#include "../point_light_common.hlsli"
// ---- Created with 3Dmigoto v1.3.16 on Fri Nov 27 15:07:18 2026

struct ShaderTypeParameter
{
    uint LightingType;             // Offset:    0
    uint SubSurfaceProfileID;      // Offset:    4
    float SubSurfaceWidth;         // Offset:    8
    float BackScatterPower;        // Offset:   12
    float SheenRate;               // Offset:   16
    float SheenTintRate;           // Offset:   20
    float SheenAperture;           // Offset:   24
    float UseSubSurfaceRate;       // Offset:   28
    float HairScatterColorShift;   // Offset:   32
    float3 HairSpecularShift;      // Offset:   36
    float FurLength;               // Offset:   48
    float2 HairRoughnessOffsetRate;// Offset:   52
    float SubSurfacePower;         // Offset:   60
    float4 Reserve[4];             // Offset:   64
};

cbuffer g_CommonParameter : register(b0)
{

  struct
  {
    float4 m_RenderTarget;
    float4 m_Viewport;
    float4 m_Misc;
    float4 m_Misc2;
  } g_CommonParameter : packoffset(c0);

}

cbuffer g_CameraParameter : register(b1)
{

  struct
  {
    row_major float3x4 m_ViewMatrix;
    row_major float3x4 m_InverseViewMatrix;
    row_major float4x4 m_ViewProjectionMatrix;
    row_major float4x4 m_InverseViewProjectionMatrix;
    row_major float4x4 m_InverseProjectionMatrix;
    row_major float4x4 m_ProjectionMatrix;
    row_major float4x4 m_MainViewToProjectionMatrix;
    row_major float3x4 m_ViewMatrixPrev;
    row_major float3x4 m_InverseViewMatrixPrev;
    row_major float4x4 m_ViewProjectionMatrixPrev;
    row_major float4x4 m_InverseViewProjectionMatrixPrev;
    row_major float4x4 m_ProjectionMatrixPrev;
    row_major float4x4 m_InverseProjectionMatrixPrev;
    row_major float4x4 m_ProjToProjPrevMatrix;
    row_major float3x4 m_ViewToViewPrevMatrix;
    row_major float3x4 m_MainViewToWorldMatrix;
    float4 m_JitterVelocity;
  } g_CameraParameter : packoffset(c0);

}

cbuffer g_LightParam : register(b2)
{

  struct
  {
    float3 m_Position;
    float3 m_Direction;
    float3 m_DiffuseColor;
    float3 m_SpecularColor;
    float4 m_Attenuation;
    float4 m_ClipMin;
    float3 m_ClipMax;
    float2 m_PlaneFadeScale;
    float4 m_ShadowTexMask;
    float4 m_PlaneRayDirection;
    row_major float3x4 m_PlaneInversMatrix;
    row_major float3x4 m_WorldViewInversMatrix;
    row_major float4x4 m_LightMapMatrix;
    row_major float4x4 m_WorldViewProjectionMatrix;
    float m_LightFadeValueStatic;
    float m_LightFadeValueDynamic;
  } g_LightParam : packoffset(c0);

}

cbuffer g_LightDrawParam : register(b3)
{

  struct
  {
    float SemiTransparency;
    float3 Padding;
  } g_LightDrawParam : packoffset(c0);

}

SamplerState g_SamplerDepth_S_s : register(s0);
SamplerState g_SamplerSubsurfaceKernel_S_s : register(s1);
SamplerState g_SamplerGBuffer_S_s : register(s2);
SamplerState g_SamplerGBuffer1_S_s : register(s3);
SamplerState g_SamplerGBuffer2_S_s : register(s4);
SamplerState g_SamplerGBuffer4_S_s : register(s5);
SamplerState g_SamplerAttenuation_S_s : register(s6);
SamplerState g_SamplerShadow_S_s : register(s7);
SamplerState g_SamplerLight_S_s : register(s8);
Texture2D<float4> g_SamplerDepth_T : register(t0);
Texture2D<float4> g_SamplerSubsurfaceKernel_T : register(t1);
StructuredBuffer<ShaderTypeParameter> g_ShaderTypeParameter : register(t2);
Texture2D<float4> g_SamplerGBuffer_T : register(t3);
Texture2D<float4> g_SamplerGBuffer1_T : register(t4);
Texture2D<float4> g_SamplerGBuffer2_T : register(t5);
Texture2D<float4> g_SamplerGBuffer4_T : register(t6);
Texture2D<float4> g_SamplerAttenuation_T : register(t7);
Texture2D<float4> g_SamplerShadow_T : register(t8);
Texture2D<float4> g_SamplerLight_T : register(t9);


// 3Dmigoto declarations
#define cmp -


void LightMain(
  float4 v0 : SV_POSITION0,
  out float4 o0 : SV_TARGET0,
  out float4 o1 : SV_TARGET1) {
  float4 r0,r1,r2,r3,r4,r5,r6,r7,r8,r9,r10,r11,r12,r13,r14;
  uint4 bitmask, uiDest;
  float4 fDest;

  r0.xy = v0.xy * g_CommonParameter.m_RenderTarget.xy + g_CommonParameter.m_RenderTarget.zw;
  r1.xy = v0.xy * g_CommonParameter.m_Viewport.xy + g_CommonParameter.m_Viewport.zw;
  r0.z = g_SamplerDepth_T.Sample(g_SamplerDepth_S_s, r0.xy).x;
  r1.z = max(9.99999997e-007, r0.z);
  r1.w = 1;
  r2.x = dot(g_CameraParameter.m_InverseProjectionMatrix._m00_m01_m02_m03, r1.xyzw);
  r2.y = dot(g_CameraParameter.m_InverseProjectionMatrix._m10_m11_m12_m13, r1.xyzw);
  r2.z = dot(g_CameraParameter.m_InverseProjectionMatrix._m20_m21_m22_m23, r1.xyzw);
  r0.z = dot(g_CameraParameter.m_InverseProjectionMatrix._m30_m31_m32_m33, r1.xyzw);
  r1.xyz = r2.xyz / r0.zzz;
  r1.w = 1;
  r2.x = dot(g_LightParam.m_WorldViewInversMatrix._m00_m01_m02_m03, r1.xyzw);
  r2.y = dot(g_LightParam.m_WorldViewInversMatrix._m10_m11_m12_m13, r1.xyzw);
  r2.z = dot(g_LightParam.m_WorldViewInversMatrix._m20_m21_m22_m23, r1.xyzw);
  r3.xyz = -g_LightParam.m_ClipMin.xyz + r2.xyz;
  r3.xyz = cmp(r3.xyz < float3(0,0,0));
  r0.z = (int)r3.y | (int)r3.x;
  r0.z = (int)r3.z | (int)r0.z;
  if (r0.z != 0) discard;
  r2.xyz = g_LightParam.m_ClipMax.xyz + -r2.xyz;
  r2.xyz = cmp(r2.xyz < float3(0,0,0));
  r0.z = (int)r2.y | (int)r2.x;
  r0.z = (int)r2.z | (int)r0.z;
  if (r0.z != 0) discard;
  r2.xyz = g_LightParam.m_Position.xyz + -r1.xyz;
  r0.z = dot(r2.xyz, r2.xyz);
  r0.w = rsqrt(r0.z);
  r3.xyz = r2.xyz * r0.www;
  r2.w = g_SamplerShadow_T.SampleLevel(g_SamplerShadow_S_s, r0.xy, 0).x;
  r3.w = -0.00100000005 + r2.w;
  r3.w = cmp(r3.w < 0);
  if (r3.w != 0) discard;
  r3.w = dot(-r3.xyz, g_LightParam.m_Direction.xyz);
  r3.w = -g_LightParam.m_Attenuation.y + r3.w;
  r4.x = g_LightParam.m_Attenuation.x + -g_LightParam.m_Attenuation.y;
  r3.w = r3.w / r4.x;
  r4.x = cmp(r3.w < 0);
  if (r4.x != 0) discard;
  r3.w = saturate(r3.w);
  r2.w = r3.w * r2.w;
  r4.x = g_LightParam.m_Attenuation.z * r0.z;
  r3.w = -r0.z * g_LightParam.m_Attenuation.z + 1;
  r3.w = cmp(r3.w < 0);
  if (r3.w != 0) discard;
  r3.w = g_LightParam.m_Attenuation.w * r0.w;
  r0.z = r3.w / r0.z;
  r4.y = 0;
  r3.w = g_SamplerAttenuation_T.Sample(g_SamplerAttenuation_S_s, r4.xy).x;
  r0.z = saturate(r3.w * r0.z);
  r0.z = r2.w * r0.z;
  r4.xyzw = g_SamplerGBuffer_T.SampleLevel(g_SamplerGBuffer_S_s, r0.xy, 0).xyzw;
  r4.xyz = float3(-0.5,-0.5,-0.5) + r4.xyz;
  r5.x = dot(g_CameraParameter.m_ViewMatrix._m00_m01_m02, r4.xyz);
  r5.y = dot(g_CameraParameter.m_ViewMatrix._m10_m11_m12, r4.xyz);
  r5.z = dot(g_CameraParameter.m_ViewMatrix._m20_m21_m22, r4.xyz);
  r2.w = dot(r5.xyz, r5.xyz);
  r2.w = rsqrt(r2.w);
  r4.xyz = r5.xyz * r2.www;
  r5.xyzw = g_SamplerGBuffer1_T.SampleLevel(g_SamplerGBuffer1_S_s, r0.xy, 0).xyzw;
  r2.w = r5.x + -r4.w;
  r2.w = g_LightDrawParam.SemiTransparency * r2.w + r4.w;
  r2.w = r2.w * 255 + 0.5;
  r2.w = (uint)r2.w;
  r3.w = 1 + -r5.x;
  r3.w = g_LightDrawParam.SemiTransparency * r3.w + r5.x;
  r6.x = g_ShaderTypeParameter[r2.w].LightingType;
  r6.y = g_ShaderTypeParameter[r2.w].SubSurfaceProfileID;
  r6.z = g_ShaderTypeParameter[r2.w].SubSurfaceWidth;
  r6.w = g_ShaderTypeParameter[r2.w].BackScatterPower;
  r7.x = g_ShaderTypeParameter[r2.w].UseSubSurfaceRate;
  r7.y = g_ShaderTypeParameter[r2.w].HairScatterColorShift;
  r7.z = g_ShaderTypeParameter[r2.w].HairSpecularShift.x;
  r7.w = g_ShaderTypeParameter[r2.w].HairSpecularShift.y;
  r8.x = g_ShaderTypeParameter[r2.w].HairSpecularShift.z;
  r8.y = g_ShaderTypeParameter[r2.w].FurLength;
  r8.z = g_ShaderTypeParameter[r2.w].HairRoughnessOffsetRate.x;
  r8.w = g_ShaderTypeParameter[r2.w].HairRoughnessOffsetRate.y;
  r3.w = cmp(0 < r3.w);
  r4.w = cmp((int)r6.x == 2);
  if (r4.w == 0) {
    r2.w = (uint)r2.w >> 5;
    r2.w = cmp((int)r2.w == 1);
    r9.xy = r5.zz * float2(-0.100000001,-0.100000001) + float2(0.400000006,0.479999989);
    r5.x = cmp(r9.y < r5.y);
    r9.yz = float2(-0.0799999982,-0.200000003) + r5.yw;
    r9.y = max(0.100000001, r9.y);
    r5.x = r5.x ? r9.x : r9.y;
    r9.x = saturate(1.25 * r9.z);
    r5.x = r5.x + -r5.y;
    r5.x = r9.x * r5.x + r5.y;
    r9.y = 0.200000003 + -r5.y;
    r9.x = r9.x * r9.y + r5.y;
    r2.w = r2.w ? r5.x : r9.x;
    r9.xyz = g_SamplerGBuffer2_T.SampleLevel(g_SamplerGBuffer2_S_s, r0.xy, 0).xyz;
    r10.xyz = r9.xyz * r9.xyz;
    r5.x = cmp(0 < r8.y);
    r11.xy = cmp(float2(0,0) < r6.wz);
    r6.z = (int)r5.x | (int)r11.x;
    r7.x = cmp(0 < r7.x);
    r12.z = r7.x ? 0 : r5.z;
    r12.y = r5.z;
    r12.xw = float2(0,1);
    r11.xz = r6.zz ? r12.yx : r12.wz;
    r5.z = cmp((int)r6.x == 1);
    r5.x = (int)r5.x | (int)r5.z;
    if (r5.x != 0) {
      r12.xyz = g_SamplerGBuffer4_T.SampleLevel(g_SamplerGBuffer4_S_s, r0.xy, 0).xyz;
      r12.xyz = r12.xyz * float3(2,2,2) + float3(-1,-1,-1);
      r0.x = dot(r12.xyz, r12.xyz);
      r0.x = rsqrt(r0.x);
      r12.xyz = r12.xyz * r0.xxx;
      r10.xyz = r10.xyz * r7.yyy;
    } else {
      r12.xyz = float3(0,0,0);
      r5.z = 0;
    }
    r0.x = r11.y ? 1.000000 : 0;
    r9.xyz = r9.xyz * r9.xyz + float3(-0.0399999991,-0.0399999991,-0.0399999991);
    r9.xyz = r11.zzz * r9.xyz + float3(0.0399999991,0.0399999991,0.0399999991);
  } else {
    r12.xyz = float3(0,0,0);
    r10.xyz = float3(1,1,1);
    r9.xyz = float3(1,1,1);
    r11.x = 1;
    r0.x = 0;
    r2.w = 1;
    r5.z = 0;
  }
  r0.y = saturate(dot(r4.xyz, r3.xyz));
  r5.x = cmp(0 < r0.z);
  r3.w = r3.w ? r5.x : 0;
  r5.x = cmp(0 < r0.y);
  r3.w = r3.w ? r5.x : 0;
  if (r3.w != 0) {
    r3.w = dot(-r1.xyz, -r1.xyz);
    r3.w = rsqrt(r3.w);
    r11.yzw = r3.www * -r1.xyz;
    if (r4.w != 0) {
      r3.w = max(0.00200000009, r5.y);
      r3.w = min(0.99000001, r3.w);
      r3.w = log2(r3.w);
      r5.x = -15 * r3.w;
      r5.y = r5.w * r5.w;
      r3.w = -r3.w * -15 + 10;
      r3.w = r5.y * r3.w + r5.x;
      r3.w = r4.w ? r3.w : 1;
      r5.x = 1 + -r0.y;
      r5.y = dot(-r11.yzw, r4.xyz);
      r5.y = r5.y + r5.y;
      r13.xyz = r4.xyz * -r5.yyy + -r11.yzw;
      r5.y = saturate(dot(r13.xyz, r3.xyz));
      r5.y = log2(r5.y);
      r3.w = r5.y * r3.w;
      r3.w = exp2(r3.w);
      r5.x = r5.x * r5.x;
      r5.x = r5.x * -3 + 3;
      r5.x = min(1, r5.x);
      r5.xyw = r5.xxx * r3.www;
    } else {
      if (r5.z != 0) {
        r3.w = 1 + -r11.x;
        r5.z = r3.w * r6.w;
        r6.x = saturate(dot(r12.xyz, r11.yzw));
        r6.z = dot(r11.yzw, r3.xyz);
        r7.x = dot(r12.xyz, r3.xyz);
        r7.y = r6.x * -0.156582996 + 1.57079637;
        r8.y = 1 + -r6.x;
        r8.y = sqrt(r8.y);
        r7.y = -r7.y * r8.y + 1.57079637;
        r8.y = abs(r7.x) * -0.156582996 + 1.57079637;
        r9.w = 1 + -abs(r7.x);
        r9.w = sqrt(r9.w);
        r10.w = r9.w * r8.y;
        r12.w = cmp(r7.x >= 0);
        r8.y = -r8.y * r9.w + 3.14159274;
        r8.y = r12.w ? r10.w : r8.y;
        r8.y = 1.57079637 + -r8.y;
        r7.y = -r8.y + r7.y;
        r7.y = 0.5 * abs(r7.y);
        r7.y = cos(r7.y);
        r13.xyz = -r7.xxx * r12.xyz + r3.xyz;
        r12.xyz = -r6.xxx * r12.xyz + r11.yzw;
        r8.y = dot(r13.xyz, r12.xyz);
        r9.w = dot(r13.xyz, r13.xyz);
        r10.w = dot(r12.xyz, r12.xyz);
        r9.w = r9.w * r10.w + 9.99999975e-005;
        r9.w = rsqrt(r9.w);
        r8.y = r9.w * r8.y;
        r12.xyz = r8.yyy * float3(0.5,-3.6500001,17) + float3(0.5,-3.98000002,-16.7800007);
        r12.x = saturate(r12.x);
        r9.w = sqrt(r12.x);
        r12.xw = float2(1.19000006,0.800000012) / r7.yy;
        r10.w = r7.y * 0.360000014 + r12.x;
        r12.x = r2.w * r2.w;
        r13.x = 1 + -r2.w;
        r8.zw = r8.zw * r13.xx + r2.ww;
        r8.zw = r8.zw * r8.zw;
        sincos(r7.z, r13.x, r14.x);
        r7.z = r13.x + r13.x;
        r13.y = r14.x * r9.w;
        r13.z = -r6.x * r6.x + 1;
        r13.z = sqrt(r13.z);
        r13.x = r13.x * r6.x;
        r13.x = r13.y * r13.z + r13.x;
        r12.x = r12.x * r9.w;
        r13.yz = float2(1.41421354,3.54490781) * r12.xx;
        r6.x = r7.x + r6.x;
        r7.x = -r7.z * r13.x + r6.x;
        r7.x = r7.x * r7.x;
        r7.x = -0.5 * r7.x;
        r7.z = r13.y * r13.y;
        r7.x = r7.x / r7.z;
        r7.x = 1.44269502 * r7.x;
        r7.x = exp2(r7.x);
        r7.x = r7.x / r13.z;
        r7.x = r7.x * r9.w;
        r7.z = saturate(r6.z * 0.5 + 0.5);
        r7.z = sqrt(r7.z);
        r7.z = 1 + -r7.z;
        r12.x = r7.z * r7.z;
        r12.x = r12.x * r12.x;
        r7.z = r12.x * r7.z;
        r7.z = r7.z * 0.953479409 + 0.0465205684;
        r7.x = r7.z * r7.x;
        r6.z = saturate(-r6.z);
        r3.w = r3.w * r6.w + -1;
        r3.w = r6.z * r3.w + 1;
        r6.z = r6.x + -r7.w;
        r6.z = r6.z * r6.z;
        r6.z = -0.5 * r6.z;
        r7.zw = r8.zw * r8.zw;
        r6.z = r6.z / r7.z;
        r6.z = 1.44269502 * r6.z;
        r6.z = exp2(r6.z);
        r8.zw = float2(2.50662827,2.50662827) * r8.zw;
        r6.z = r6.z / r8.z;
        r7.z = 1 / r10.w;
        r8.y = -r8.y * 0.800000012 + 0.600000024;
        r8.y = r7.z * r8.y + 1;
        r8.y = r9.w * r8.y;
        r8.z = -r8.y * r8.y + 1;
        r8.z = max(0, r8.z);
        r8.z = sqrt(r8.z);
        r8.z = -r7.y * r8.z + 1;
        r9.w = r8.z * r8.z;
        r9.w = r9.w * r9.w;
        r8.z = r9.w * r8.z;
        r8.z = min(1, r8.z);
        r8.z = r8.z * 0.953479409 + 0.0465205684;
        r8.z = 1 + -r8.z;
        r8.z = r8.z * r8.z;
        r7.z = r8.y * r7.z;
        r7.z = -r7.z * r7.z + 1;
        r7.z = sqrt(r7.z);
        r7.xz = float2(0.25,0.5) * r7.xz;
        r7.z = r7.z / r7.y;
        r10.xyz = log2(abs(r10.xyz));
        r13.xyz = r10.xyz * r7.zzz;
        r13.xyz = exp2(r13.xyz);
        r13.xyz = min(float3(1,1,1), r13.xyz);
        r12.xy = float2(1.44269502,1.44269502) * r12.yz;
        r12.xy = exp2(r12.xy);
        r6.z = r12.x * r6.z;
        r6.z = r6.z * r8.z;
        r13.xyz = r6.zzz * r13.xyz;
        r13.xyz = r13.xyz * r5.zzz;
        r13.xyz = r7.xxx * r3.www + r13.xyz;
        r3.w = r6.x + -r8.x;
        r3.w = r3.w * r3.w;
        r3.w = -0.5 * r3.w;
        r3.w = r3.w / r7.w;
        r3.w = 1.44269502 * r3.w;
        r3.w = exp2(r3.w);
        r3.w = r3.w / r8.w;
        r5.z = -r7.y * 0.5 + 1;
        r6.x = r5.z * r5.z;
        r6.x = r6.x * r6.x;
        r5.z = r6.x * r5.z;
        r5.z = min(1, r5.z);
        r5.z = r5.z * 0.953479409 + 0.0465205684;
        r6.x = 1 + -r5.z;
        r6.x = r6.x * r6.x;
        r5.z = r6.x * r5.z;
        r7.xyz = r12.www * r10.xyz;
        r7.xyz = exp2(r7.xyz);
        r7.xyz = min(float3(1,1,1), r7.xyz);
        r3.w = r3.w * r12.y;
        r3.w = r3.w * r5.z;
        r7.xyz = r3.www * r7.xyz + r13.xyz;
        r5.xyw = min(float3(0,0,0), -r7.xyz);
        r5.xyw = -r5.xyw;
      } else {
        r3.w = cmp(0 < r0.x);
        if (r3.w != 0) {
          r3.w = dot(r4.xyz, r11.yzw);
          r7.xyz = r2.xyz * r0.www + r11.yzw;
          r5.z = dot(r7.xyz, r7.xyz);
          r5.z = rsqrt(r5.z);
          r7.xyz = r7.xyz * r5.zzz;
          r5.z = saturate(dot(r11.yzw, r7.xyz));
          r8.xyz = float3(1,1,1) + -r9.xyz;
          r5.z = 1 + -r5.z;
          r6.x = r5.z * r5.z;
          r6.x = r6.x * r6.x;
          r5.z = r6.x * r5.z;
          r8.xyz = r8.xyz * r5.zzz + r9.xyz;
          r5.z = saturate(dot(r4.xyz, r7.xyz));
          r6.x = r2.w * r2.w;
          r6.x = max(0.00100000005, r6.x);
          r6.z = r6.x * r6.x;
          r7.x = max(0.00100000005, r6.z);
          r5.z = r5.z * r5.z;
          r7.y = r6.x * r6.x + -1;
          r7.y = r5.z * r7.y + 1;
          r7.y = r7.y * r7.y;
          r7.y = 3.14159274 * r7.y;
          r7.y = rcp(r7.y);
          r6.z = r7.y * r6.z;
          r7.y = r7.x * r7.x;
          r7.x = r7.x * r7.x + -1;
          r5.z = r5.z * r7.x + 1;
          r5.z = r5.z * r5.z;
          r5.z = 3.14159274 * r5.z;
          r5.z = rcp(r5.z);
          r5.z = r7.y * r5.z;
          r7.x = 1 + r2.w;
          r7.x = r7.x * r7.x;
          r7.y = 0.125 * r7.x;
          r7.x = -r7.x * 0.125 + 1;
          r7.z = r0.y * r7.x + r7.y;
          r7.z = rcp(r7.z);
          r7.z = r7.z * r0.y;
          r7.x = abs(r3.w) * r7.x + r7.y;
          r7.x = rcp(r7.x);
          r7.x = r7.x * abs(r3.w);
          r7.x = r7.z * r7.x;
          r6.x = 1 + r6.x;
          r6.x = r6.x * r6.x;
          r7.y = 0.125 * r6.x;
          r6.x = -r6.x * 0.125 + 1;
          r7.z = r0.y * r6.x + r7.y;
          r7.z = rcp(r7.z);
          r7.z = r7.z * r0.y;
          r6.x = abs(r3.w) * r6.x + r7.y;
          r6.x = rcp(r6.x);
          r6.x = r6.x * abs(r3.w);
          r6.x = r7.z * r6.x;
          r0.x = r0.x * -0.150000006 + 1;
          r5.z = r6.x * r5.z;
          r6.x = r6.z * r7.x + -r5.z;
          r0.x = r0.x * r6.x + r5.z;
          r7.xyz = r8.xyz * r0.xxx;
          r0.x = abs(r3.w) * r0.y;
          r0.x = r0.x * 4 + 9.99999994e-009;
          r0.x = rcp(r0.x);
          r5.xyw = r7.xyz * r0.xxx;
        } else {
          r0.x = dot(r4.xyz, r11.yzw);
          r2.xyz = r2.xyz * r0.www + r11.yzw;
          r0.w = dot(r2.xyz, r2.xyz);
          r0.w = rsqrt(r0.w);
          r2.xyz = r2.xyz * r0.www;
          r0.w = saturate(dot(r11.yzw, r2.xyz));
          r7.xyz = float3(1,1,1) + -r9.xyz;
          r0.w = 1 + -r0.w;
          r3.w = r0.w * r0.w;
          r3.w = r3.w * r3.w;
          r0.w = r3.w * r0.w;
          r7.xyz = r7.xyz * r0.www + r9.xyz;
          r0.w = r0.y * abs(r0.x);
          r2.x = saturate(dot(r4.xyz, r2.xyz));
          r2.y = r2.w * r2.w;
          r2.y = max(0.00100000005, r2.y);
          r2.z = r2.y * r2.y;
          r2.x = r2.x * r2.x;
          r2.y = r2.y * r2.y + -1;
          r2.x = r2.x * r2.y + 1;
          r2.x = r2.x * r2.x;
          r2.x = 3.14159274 * r2.x;
          r2.x = rcp(r2.x);
          r2.y = 1 + r2.w;
          r2.xy = r2.zy * r2.xy;
          r2.z = 0.125 * r2.y;
          r2.y = -r2.y * 0.125 + 1;
          r2.w = r0.y * r2.y + r2.z;
          r2.w = rcp(r2.w);
          r2.w = r2.w * r0.y;
          r2.y = abs(r0.x) * r2.y + r2.z;
          r2.y = rcp(r2.y);
          r0.x = r2.y * abs(r0.x);
          r0.x = r2.w * r0.x;
          r2.xyz = r7.xyz * r2.xxx;
          r2.xyz = r2.xyz * r0.xxx;
          r0.x = 4 * r0.w;
          r0.x = rcp(r0.x);
          r2.xyz = r2.xyz * r0.xxx;
          r0.x = cmp(0 >= r0.w);
          r5.xyw = r0.xxx ? float3(0,0,0) : r2.xyz;
        }
      }
    }
    r0.x = 3.14159274 * r0.y;
    r0.w = r4.w ? 1.000000 : 0;
    r2.x = -r0.y * 3.14159274 + 1;
    r0.x = r0.w * r2.x + r0.x;
    r0.x = r0.x * r0.z;
    r2.xyz = r5.xyw * r0.xxx;
    r2.xyz = min(float3(100,100,100), r2.xyz);
  } else {
    r2.xyz = float3(0,0,0);
  }
  r0.xyw = r0.yyy * r0.zzz;
  r2.w = cmp(r11.x < 1);
  if (r2.w != 0) {
    r2.w = 4 * r11.x;
    r2.w = -r2.w * r2.w;
    r3.w = (uint)r6.y;
    r5.x = 0.015625 * r3.w;
    r5.yzw = float3(0.875,0.90625,0.9375);
    r6.xyz = g_SamplerSubsurfaceKernel_T.SampleLevel(g_SamplerSubsurfaceKernel_S_s, r5.yx, 0).xyz;
    r7.xyz = float3(40.0748634,10.304965,1.58537912) * r2.www;
    r7.xyz = exp2(r7.xyz);
    r8.xyz = g_SamplerSubsurfaceKernel_T.SampleLevel(g_SamplerSubsurfaceKernel_S_s, r5.zx, 0).xyz;
    r8.xyz = r8.xyz * r7.yyy;
    r6.xyz = r6.xyz * r7.xxx + r8.xyz;
    r5.xyz = g_SamplerSubsurfaceKernel_T.SampleLevel(g_SamplerSubsurfaceKernel_S_s, r5.wx, 0).xyz;
    r5.xyz = r5.xyz * r7.zzz + r6.xyz;
    r2.w = dot(r3.xyz, -r4.xyz);
    r2.w = saturate(0.300000012 + r2.w);
    r3.xyz = r5.xyz * r2.www;
    r3.xyz = r3.xyz * r0.zzz;
    r0.xyw = r3.xyz * r6.www + r0.www;
  }
  r0.xyz = g_LightParam.m_DiffuseColor.xyz * r0.xyw;
  r3.xyz = g_LightParam.m_SpecularColor.xyz * r2.xyz;
  r0.w = r2.x + r2.y;
  r0.w = r0.w + r2.z;
  o1.w = 0.333333343 * r0.w;
  r2.x = dot(g_LightParam.m_LightMapMatrix._m00_m01_m02_m03, r1.xyzw);
  r2.y = dot(g_LightParam.m_LightMapMatrix._m10_m11_m12_m13, r1.xyzw);
  r0.w = dot(g_LightParam.m_LightMapMatrix._m30_m31_m32_m33, r1.xyzw);
  r1.xy = r2.xy / r0.ww;
  r1.xy = r1.xy * float2(0.5,0.5) + float2(0.5,0.5);
  r1.xyz = g_SamplerLight_T.Sample(g_SamplerLight_S_s, r1.xy).xyz;
  r1.xyz = r1.xyz * r1.xyz;
  o0.xyz = r1.xyz * r0.xyz;
  o1.xyz = r3.xyz * r1.xyz;
  o0.w = 1;
  return;
}

#include "../screen_space_shadows.hlsli"

void main(
  float4 v0 : SV_POSITION0,
  out float4 o0 : SV_TARGET0,
  out float4 o1 : SV_TARGET1) {
  LightMain(v0, o0, o1);
  float2 uv = v0.xy * g_CommonParameter.m_RenderTarget.xy + g_CommonParameter.m_RenderTarget.zw;
  float depth = g_SamplerDepth_T.SampleLevel(g_SamplerDepth_S_s, uv, 0).x;
  float4 clip_pos = float4(v0.xy * g_CommonParameter.m_Viewport.xy + g_CommonParameter.m_Viewport.zw, max(9.99999997e-007, depth), 1);
  float4 view_pos = float4(dot(g_CameraParameter.m_InverseProjectionMatrix._m00_m01_m02_m03, clip_pos),
                           dot(g_CameraParameter.m_InverseProjectionMatrix._m10_m11_m12_m13, clip_pos),
                           dot(g_CameraParameter.m_InverseProjectionMatrix._m20_m21_m22_m23, clip_pos),
                           dot(g_CameraParameter.m_InverseProjectionMatrix._m30_m31_m32_m33, clip_pos));
  float3 pos = view_pos.xyz / view_pos.w;
  float3 n = g_SamplerGBuffer_T.SampleLevel(g_SamplerGBuffer_S_s, uv, 0).xyz - 0.5;
  n = normalize(float3(dot(g_CameraParameter.m_ViewMatrix._m00_m01_m02, n),
                       dot(g_CameraParameter.m_ViewMatrix._m10_m11_m12, n),
                       dot(g_CameraParameter.m_ViewMatrix._m20_m21_m22, n)));
  o0.xyz *= PointLightBrdfScale(n, pos, normalize(g_LightParam.m_Position.xyz - pos), uv);
  // mod: contact shadows (diffuse + specular)
  [branch]
  if (any(o0.xyz > 0.f) || any(o1.xyz > 0.f)) {
    float contact = ScreenSpaceShadowLight(v0.xy, pos, n, g_LightParam.m_Position.xyz - pos, false);
    o0.xyz *= contact;
    o1 *= contact;
  }
}
