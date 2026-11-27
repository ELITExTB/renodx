// Light pre-pass light (point/spot), generated from the 3Dmigoto decompile.
// Only used when a diffuse BRDF other than Lambert is selected (otherwise the original shader runs):
// the diffuse output is scaled by BRDF / Lambert, see point_light_common.hlsli.
#include "../point_light_common.hlsli"
// ---- Created with 3Dmigoto v1.3.16 on Fri Nov 27 15:07:31 2026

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
SamplerState g_SamplerOcclusion_S_s : register(s1);
SamplerState g_SamplerSubsurfaceKernel_S_s : register(s2);
SamplerState g_SamplerGBuffer_S_s : register(s3);
SamplerState g_SamplerGBuffer1_S_s : register(s4);
SamplerState g_SamplerGBuffer2_S_s : register(s5);
SamplerState g_SamplerGBuffer4_S_s : register(s6);
Texture2D<float4> g_SamplerDepth_T : register(t0);
Texture2D<float4> g_SamplerOcclusion_T : register(t1);
Texture2D<float4> g_SamplerSubsurfaceKernel_T : register(t2);
StructuredBuffer<ShaderTypeParameter> g_ShaderTypeParameter : register(t3);
Texture2D<float4> g_SamplerGBuffer_T : register(t4);
Texture2D<float4> g_SamplerGBuffer1_T : register(t5);
Texture2D<float4> g_SamplerGBuffer2_T : register(t6);
Texture2D<float4> g_SamplerGBuffer4_T : register(t7);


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
  r1.xyzw = g_SamplerGBuffer_T.SampleLevel(g_SamplerGBuffer_S_s, r0.xy, 0).xyzw;
  r1.xyz = float3(-0.5,-0.5,-0.5) + r1.xyz;
  r2.x = dot(g_CameraParameter.m_ViewMatrix._m00_m01_m02, r1.xyz);
  r2.y = dot(g_CameraParameter.m_ViewMatrix._m10_m11_m12, r1.xyz);
  r2.z = dot(g_CameraParameter.m_ViewMatrix._m20_m21_m22, r1.xyz);
  r0.z = dot(r2.xyz, r2.xyz);
  r0.z = rsqrt(r0.z);
  r1.xyz = r2.xyz * r0.zzz;
  r2.xy = v0.xy * g_CommonParameter.m_Viewport.xy + g_CommonParameter.m_Viewport.zw;
  r0.z = g_SamplerDepth_T.Sample(g_SamplerDepth_S_s, r0.xy).x;
  r2.z = max(9.99999997e-007, r0.z);
  r2.w = 1;
  r3.x = dot(g_CameraParameter.m_InverseProjectionMatrix._m00_m01_m02_m03, r2.xyzw);
  r3.y = dot(g_CameraParameter.m_InverseProjectionMatrix._m10_m11_m12_m13, r2.xyzw);
  r3.z = dot(g_CameraParameter.m_InverseProjectionMatrix._m20_m21_m22_m23, r2.xyzw);
  r0.z = dot(g_CameraParameter.m_InverseProjectionMatrix._m30_m31_m32_m33, r2.xyzw);
  r2.xyz = r3.xyz / r0.zzz;
  r0.z = dot(-r2.xyz, -r2.xyz);
  r0.z = rsqrt(r0.z);
  r3.xyz = -r2.xyz * r0.zzz;
  r4.xyzw = g_SamplerGBuffer1_T.SampleLevel(g_SamplerGBuffer1_S_s, r0.xy, 0).xyzw;
  r0.w = r4.x + -r1.w;
  r0.w = g_LightDrawParam.SemiTransparency * r0.w + r1.w;
  r0.w = r0.w * 255 + 0.5;
  r0.w = (uint)r0.w;
  r1.w = 1 + -r4.x;
  r1.w = g_LightDrawParam.SemiTransparency * r1.w + r4.x;
  r5.x = g_ShaderTypeParameter[r0.w].LightingType;
  r5.y = g_ShaderTypeParameter[r0.w].SubSurfaceProfileID;
  r5.z = g_ShaderTypeParameter[r0.w].SubSurfaceWidth;
  r5.w = g_ShaderTypeParameter[r0.w].BackScatterPower;
  r6.x = g_ShaderTypeParameter[r0.w].UseSubSurfaceRate;
  r6.y = g_ShaderTypeParameter[r0.w].HairScatterColorShift;
  r6.z = g_ShaderTypeParameter[r0.w].HairSpecularShift.x;
  r6.w = g_ShaderTypeParameter[r0.w].HairSpecularShift.y;
  r7.x = g_ShaderTypeParameter[r0.w].HairSpecularShift.z;
  r7.y = g_ShaderTypeParameter[r0.w].FurLength;
  r7.z = g_ShaderTypeParameter[r0.w].HairRoughnessOffsetRate.x;
  r7.w = g_ShaderTypeParameter[r0.w].HairRoughnessOffsetRate.y;
  r1.w = cmp(0 < r1.w);
  r8.xy = cmp((int2)r5.xx == int2(3,2));
  if (r8.y == 0) {
    r2.w = (uint)r0.w >> 5;
    r2.w = cmp((int)r2.w == 1);
    r8.zw = r4.zz * float2(-0.100000001,-0.100000001) + float2(0.400000006,0.479999989);
    r3.w = cmp(r8.w < r4.y);
    r9.xy = float2(-0.0799999982,-0.200000003) + r4.yw;
    r4.x = max(0.100000001, r9.x);
    r3.w = r3.w ? r8.z : r4.x;
    r4.x = saturate(1.25 * r9.y);
    r3.w = r3.w + -r4.y;
    r3.w = r4.x * r3.w + r4.y;
    r8.z = 0.200000003 + -r4.y;
    r4.x = r4.x * r8.z + r4.y;
    r2.w = r2.w ? r3.w : r4.x;
    r9.xyz = g_SamplerGBuffer2_T.SampleLevel(g_SamplerGBuffer2_S_s, r0.xy, 0).xyz;
    r10.xyz = r9.xyz * r9.xyz;
    r3.w = cmp(0 < r7.y);
    r8.zw = cmp(float2(0,0) < r5.wz);
    r4.x = (int)r3.w | (int)r8.z;
    r5.z = cmp(0 < r6.x);
    r11.z = r5.z ? 0 : r4.z;
    r11.y = r4.z;
    r11.xw = float2(0,1);
    r4.xz = r4.xx ? r11.yx : r11.wz;
    r5.x = cmp((int)r5.x == 1);
    r3.w = (int)r3.w | (int)r5.x;
    if (r3.w != 0) {
      r11.xyz = g_SamplerGBuffer4_T.SampleLevel(g_SamplerGBuffer4_S_s, r0.xy, 0).xyz;
      r11.xyz = r11.xyz * float3(2,2,2) + float3(-1,-1,-1);
      r3.w = dot(r11.xyz, r11.xyz);
      r3.w = rsqrt(r3.w);
      r11.xyz = r11.xyz * r3.www;
      r10.xyz = r10.xyz * r6.yyy;
    } else {
      r11.xyz = float3(0,0,0);
      r5.x = 0;
    }
    r3.w = r8.w ? 1.000000 : 0;
    r9.xyz = r9.xyz * r9.xyz + float3(-0.0399999991,-0.0399999991,-0.0399999991);
    r9.xyz = r4.zzz * r9.xyz + float3(0.0399999991,0.0399999991,0.0399999991);
  } else {
    r11.xyz = float3(0,0,0);
    r10.xyz = float3(1,1,1);
    r9.xyz = float3(1,1,1);
    r4.x = 1;
    r3.w = 0;
    r2.w = 1;
    r5.x = 0;
  }
  r6.xy = g_LightParam.m_Attenuation.xy * r2.zz + g_LightParam.m_Attenuation.zz;
  r8.zw = r6.xy * r6.xy;
  r6.xy = r8.zw * r6.xy;
  r6.xy = max(g_LightParam.m_Attenuation.ww, r6.xy);
  r6.xy = min(float2(1,1), r6.xy);
  r0.x = g_SamplerOcclusion_T.Sample(g_SamplerOcclusion_S_s, r0.xy).x;
  r0.y = (uint)r0.w >> 5;
  r0.y = cmp((int)r0.y == 1);
  r0.y = r0.y ? 1.000000 : 0;
  r0.w = 1 + -r0.x;
  r0.x = r0.y * r0.w + r0.x;
  r0.y = saturate(dot(r1.xyz, g_LightParam.m_Direction.xyz));
  r12.xyz = -r2.xyz * r0.zzz + -g_LightParam.m_Direction.xyz;
  r12.xyz = r12.xyz * float3(0.5,0.5,0.5) + g_LightParam.m_Direction.xyz;
  r0.w = dot(r12.xyz, r12.xyz);
  r0.w = rsqrt(r0.w);
  r12.xyz = r12.xyz * r0.www;
  r13.y = saturate(dot(r1.xyz, r12.xyz));
  r13.x = max(0.0399999991, r0.x);
  r12.xyz = r8.xxx ? r12.xyz : g_LightParam.m_Direction.xyz;
  r8.xz = r8.xx ? r13.xy : r0.xy;
  r13.xy = cmp(float2(0,0) < r8.xz);
  r0.w = r1.w ? r13.x : 0;
  r0.w = r13.y ? r0.w : 0;
  if (r0.w != 0) {
    if (r8.y != 0) {
      r0.w = max(0.00200000009, r4.y);
      r0.w = min(0.99000001, r0.w);
      r0.w = log2(r0.w);
      r1.w = -15 * r0.w;
      r4.y = r4.w * r4.w;
      r0.w = -r0.w * -15 + 10;
      r0.w = r4.y * r0.w + r1.w;
      r0.w = r8.y ? r0.w : 1;
      r1.w = 1 + -r8.z;
      r4.y = dot(-r3.xyz, r1.xyz);
      r4.y = r4.y + r4.y;
      r4.yzw = r1.xyz * -r4.yyy + -r3.xyz;
      r4.y = saturate(dot(r4.yzw, r12.xyz));
      r4.y = log2(r4.y);
      r0.w = r4.y * r0.w;
      r0.w = exp2(r0.w);
      r1.w = r1.w * r1.w;
      r1.w = r1.w * -3 + 3;
      r1.w = min(1, r1.w);
      r4.yzw = r1.www * r0.www;
    } else {
      if (r5.x != 0) {
        r0.w = 1 + -r4.x;
        r1.w = r0.w * r5.w;
        r5.x = saturate(dot(r11.xyz, r3.xyz));
        r5.z = dot(r3.xyz, r12.xyz);
        r7.y = dot(r11.xyz, r12.xyz);
        r8.w = r5.x * -0.156582996 + 1.57079637;
        r9.w = 1 + -r5.x;
        r9.w = sqrt(r9.w);
        r8.w = -r8.w * r9.w + 1.57079637;
        r9.w = abs(r7.y) * -0.156582996 + 1.57079637;
        r10.w = 1 + -abs(r7.y);
        r10.w = sqrt(r10.w);
        r11.w = r10.w * r9.w;
        r12.w = cmp(r7.y >= 0);
        r9.w = -r9.w * r10.w + 3.14159274;
        r9.w = r12.w ? r11.w : r9.w;
        r9.w = 1.57079637 + -r9.w;
        r8.w = -r9.w + r8.w;
        r8.w = 0.5 * abs(r8.w);
        r8.w = cos(r8.w);
        r13.xyz = -r7.yyy * r11.xyz + r12.xyz;
        r11.xyz = -r5.xxx * r11.xyz + r3.xyz;
        r9.w = dot(r13.xyz, r11.xyz);
        r10.w = dot(r13.xyz, r13.xyz);
        r11.x = dot(r11.xyz, r11.xyz);
        r10.w = r10.w * r11.x + 9.99999975e-005;
        r10.w = rsqrt(r10.w);
        r9.w = r10.w * r9.w;
        r11.xyz = r9.www * float3(0.5,-3.6500001,17) + float3(0.5,-3.98000002,-16.7800007);
        r11.x = saturate(r11.x);
        r10.w = sqrt(r11.x);
        r11.xw = float2(1.19000006,0.800000012) / r8.ww;
        r11.x = r8.w * 0.360000014 + r11.x;
        r12.w = r2.w * r2.w;
        r13.x = 1 + -r2.w;
        r7.zw = r7.zw * r13.xx + r2.ww;
        r7.zw = r7.zw * r7.zw;
        sincos(r6.z, r13.x, r14.x);
        r6.z = r13.x + r13.x;
        r13.y = r14.x * r10.w;
        r13.z = -r5.x * r5.x + 1;
        r13.z = sqrt(r13.z);
        r13.x = r13.x * r5.x;
        r13.x = r13.y * r13.z + r13.x;
        r12.w = r12.w * r10.w;
        r13.yz = float2(1.41421354,3.54490781) * r12.ww;
        r5.x = r7.y + r5.x;
        r6.z = -r6.z * r13.x + r5.x;
        r6.z = r6.z * r6.z;
        r6.z = -0.5 * r6.z;
        r7.y = r13.y * r13.y;
        r6.z = r6.z / r7.y;
        r6.z = 1.44269502 * r6.z;
        r6.z = exp2(r6.z);
        r6.z = r6.z / r13.z;
        r6.z = r6.z * r10.w;
        r7.y = saturate(r5.z * 0.5 + 0.5);
        r7.y = sqrt(r7.y);
        r7.y = 1 + -r7.y;
        r12.w = r7.y * r7.y;
        r12.w = r12.w * r12.w;
        r7.y = r12.w * r7.y;
        r7.y = r7.y * 0.953479409 + 0.0465205684;
        r6.z = r7.y * r6.z;
        r6.z = 0.25 * r6.z;
        r5.z = saturate(-r5.z);
        r0.w = r0.w * r5.w + -1;
        r0.w = r5.z * r0.w + 1;
        r5.z = r5.x + -r6.w;
        r5.z = r5.z * r5.z;
        r5.z = -0.5 * r5.z;
        r13.xy = r7.zw * r7.zw;
        r5.z = r5.z / r13.x;
        r5.z = 1.44269502 * r5.z;
        r5.z = exp2(r5.z);
        r7.yz = float2(2.50662827,2.50662827) * r7.zw;
        r5.z = r5.z / r7.y;
        r6.w = 1 / r11.x;
        r7.y = -r9.w * 0.800000012 + 0.600000024;
        r7.y = r6.w * r7.y + 1;
        r7.y = r10.w * r7.y;
        r7.w = -r7.y * r7.y + 1;
        r7.w = max(0, r7.w);
        r7.w = sqrt(r7.w);
        r7.w = -r8.w * r7.w + 1;
        r9.w = r7.w * r7.w;
        r9.w = r9.w * r9.w;
        r7.w = r9.w * r7.w;
        r7.w = min(1, r7.w);
        r7.w = r7.w * 0.953479409 + 0.0465205684;
        r7.w = 1 + -r7.w;
        r7.w = r7.w * r7.w;
        r6.w = r7.y * r6.w;
        r6.w = -r6.w * r6.w + 1;
        r6.w = sqrt(r6.w);
        r6.w = 0.5 * r6.w;
        r6.w = r6.w / r8.w;
        r10.xyz = log2(abs(r10.xyz));
        r13.xzw = r10.xyz * r6.www;
        r13.xzw = exp2(r13.xzw);
        r13.xzw = min(float3(1,1,1), r13.xzw);
        r11.xy = float2(1.44269502,1.44269502) * r11.yz;
        r11.xy = exp2(r11.xy);
        r5.z = r11.x * r5.z;
        r5.z = r5.z * r7.w;
        r13.xzw = r5.zzz * r13.xzw;
        r13.xzw = r13.xzw * r1.www;
        r13.xzw = r6.zzz * r0.www + r13.xzw;
        r0.w = r5.x + -r7.x;
        r0.w = r0.w * r0.w;
        r0.w = -0.5 * r0.w;
        r0.w = r0.w / r13.y;
        r0.w = 1.44269502 * r0.w;
        r0.w = exp2(r0.w);
        r0.w = r0.w / r7.z;
        r1.w = -r8.w * 0.5 + 1;
        r5.x = r1.w * r1.w;
        r5.x = r5.x * r5.x;
        r1.w = r5.x * r1.w;
        r1.w = min(1, r1.w);
        r1.w = r1.w * 0.953479409 + 0.0465205684;
        r5.x = 1 + -r1.w;
        r5.x = r5.x * r5.x;
        r1.w = r5.x * r1.w;
        r7.xyz = r11.www * r10.xyz;
        r7.xyz = exp2(r7.xyz);
        r7.xyz = min(float3(1,1,1), r7.xyz);
        r0.w = r0.w * r11.y;
        r0.w = r0.w * r1.w;
        r7.xyz = r0.www * r7.xyz + r13.xzw;
        r4.yzw = min(float3(0,0,0), -r7.xyz);
        r4.yzw = -r4.yzw;
      } else {
        r0.w = cmp(0 < r3.w);
        if (r0.w != 0) {
          r0.w = saturate(dot(r1.xyz, r12.xyz));
          r1.w = dot(r1.xyz, r3.xyz);
          r7.xyz = -r2.xyz * r0.zzz + r12.xyz;
          r5.x = dot(r7.xyz, r7.xyz);
          r5.x = rsqrt(r5.x);
          r7.xyz = r7.xyz * r5.xxx;
          r5.x = saturate(dot(r3.xyz, r7.xyz));
          r10.xyz = float3(1,1,1) + -r9.xyz;
          r5.x = 1 + -r5.x;
          r5.z = r5.x * r5.x;
          r5.z = r5.z * r5.z;
          r5.x = r5.z * r5.x;
          r10.xyz = r10.xyz * r5.xxx + r9.xyz;
          r5.x = saturate(dot(r1.xyz, r7.xyz));
          r5.z = r2.w * r2.w;
          r5.z = max(0.00100000005, r5.z);
          r6.z = r5.z * r5.z;
          r6.w = max(0.00100000005, r6.z);
          r5.x = r5.x * r5.x;
          r7.x = r5.z * r5.z + -1;
          r7.x = r5.x * r7.x + 1;
          r7.x = r7.x * r7.x;
          r7.x = 3.14159274 * r7.x;
          r7.x = rcp(r7.x);
          r6.z = r7.x * r6.z;
          r7.x = r6.w * r6.w;
          r6.w = r6.w * r6.w + -1;
          r5.x = r5.x * r6.w + 1;
          r5.x = r5.x * r5.x;
          r5.x = 3.14159274 * r5.x;
          r5.x = rcp(r5.x);
          r5.x = r7.x * r5.x;
          r6.w = 1 + r2.w;
          r6.w = r6.w * r6.w;
          r7.x = 0.125 * r6.w;
          r6.w = -r6.w * 0.125 + 1;
          r7.y = r0.w * r6.w + r7.x;
          r7.y = rcp(r7.y);
          r7.y = r7.y * r0.w;
          r6.w = abs(r1.w) * r6.w + r7.x;
          r6.w = rcp(r6.w);
          r6.w = r6.w * abs(r1.w);
          r6.w = r7.y * r6.w;
          r5.z = 1 + r5.z;
          r5.z = r5.z * r5.z;
          r7.x = 0.125 * r5.z;
          r5.z = -r5.z * 0.125 + 1;
          r7.y = r0.w * r5.z + r7.x;
          r7.y = rcp(r7.y);
          r7.y = r7.y * r0.w;
          r5.z = abs(r1.w) * r5.z + r7.x;
          r5.z = rcp(r5.z);
          r5.z = r5.z * abs(r1.w);
          r5.z = r7.y * r5.z;
          r3.w = r3.w * -0.150000006 + 1;
          r5.x = r5.x * r5.z;
          r5.z = r6.z * r6.w + -r5.x;
          r3.w = r3.w * r5.z + r5.x;
          r7.xyz = r10.xyz * r3.www;
          r0.w = abs(r1.w) * r0.w;
          r0.w = r0.w * 4 + 9.99999994e-009;
          r0.w = rcp(r0.w);
          r4.yzw = r7.xyz * r0.www;
        } else {
          r0.w = saturate(dot(r1.xyz, r12.xyz));
          r1.w = dot(r1.xyz, r3.xyz);
          r2.xyz = -r2.xyz * r0.zzz + r12.xyz;
          r0.z = dot(r2.xyz, r2.xyz);
          r0.z = rsqrt(r0.z);
          r2.xyz = r2.xyz * r0.zzz;
          r0.z = saturate(dot(r3.xyz, r2.xyz));
          r3.xyz = float3(1,1,1) + -r9.xyz;
          r0.z = 1 + -r0.z;
          r3.w = r0.z * r0.z;
          r3.w = r3.w * r3.w;
          r0.z = r3.w * r0.z;
          r3.xyz = r3.xyz * r0.zzz + r9.xyz;
          r0.z = abs(r1.w) * r0.w;
          r2.x = saturate(dot(r1.xyz, r2.xyz));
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
          r2.w = r0.w * r2.y + r2.z;
          r2.w = rcp(r2.w);
          r0.w = r2.w * r0.w;
          r2.y = abs(r1.w) * r2.y + r2.z;
          r2.y = rcp(r2.y);
          r1.w = r2.y * abs(r1.w);
          r0.w = r1.w * r0.w;
          r2.xyz = r3.xyz * r2.xxx;
          r2.xyz = r2.xyz * r0.www;
          r0.w = 4 * r0.z;
          r0.w = rcp(r0.w);
          r2.xyz = r2.xyz * r0.www;
          r0.z = cmp(0 >= r0.z);
          r4.yzw = r0.zzz ? float3(0,0,0) : r2.xyz;
        }
      }
    }
    r0.z = 3.14159274 * r8.z;
    r0.w = r8.y ? 1.000000 : 0;
    r1.w = -r8.z * 3.14159274 + 1;
    r0.z = r0.w * r1.w + r0.z;
    r0.z = r0.z * r8.x;
    r2.xyz = r4.yzw * r0.zzz;
    r2.xyz = min(float3(100,100,100), r2.xyz);
  } else {
    r2.xyz = float3(0,0,0);
  }
  r0.yzw = r0.yyy * r0.xxx;
  r1.w = cmp(r4.x < 1);
  if (r1.w != 0) {
    r1.w = 4 * r4.x;
    r1.w = -r1.w * r1.w;
    r2.w = (uint)r5.y;
    r3.x = 0.015625 * r2.w;
    r3.yzw = float3(0.875,0.90625,0.9375);
    r4.xyz = g_SamplerSubsurfaceKernel_T.SampleLevel(g_SamplerSubsurfaceKernel_S_s, r3.yx, 0).xyz;
    r5.xyz = float3(40.0748634,10.304965,1.58537912) * r1.www;
    r5.xyz = exp2(r5.xyz);
    r7.xyz = g_SamplerSubsurfaceKernel_T.SampleLevel(g_SamplerSubsurfaceKernel_S_s, r3.zx, 0).xyz;
    r7.xyz = r7.xyz * r5.yyy;
    r4.xyz = r4.xyz * r5.xxx + r7.xyz;
    r3.xyz = g_SamplerSubsurfaceKernel_T.SampleLevel(g_SamplerSubsurfaceKernel_S_s, r3.wx, 0).xyz;
    r3.xyz = r3.xyz * r5.zzz + r4.xyz;
    r1.x = dot(r12.xyz, -r1.xyz);
    r1.x = saturate(0.300000012 + r1.x);
    r1.xyz = r3.xyz * r1.xxx;
    r1.xyz = r1.xyz * r0.xxx;
    r0.yzw = r1.xyz * r5.www + r0.www;
  }
  r0.xyz = g_LightParam.m_DiffuseColor.xyz * r0.yzw;
  r1.xyz = g_LightParam.m_SpecularColor.xyz * r2.xyz;
  r0.w = r2.x + r2.y;
  r0.w = r0.w + r2.z;
  o1.w = 0.333333343 * r0.w;
  o0.xyz = r0.xyz * r6.xxx;
  o1.xyz = r1.xyz * r6.yyy;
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
