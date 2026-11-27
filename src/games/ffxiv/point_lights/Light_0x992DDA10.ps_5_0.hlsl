// Light pre-pass light (directional/plane), generated from the 3Dmigoto decompile.
// Only used when a diffuse BRDF other than Lambert is selected (otherwise the original shader runs):
// the diffuse output is scaled by BRDF / Lambert, see point_light_common.hlsli.
#include "../point_light_common.hlsli"
// ---- Created with 3Dmigoto v1.3.16 on Fri Nov 27 15:08:47 2026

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

cbuffer g_ShadowBiasParameter : register(b4)
{

  struct
  {
    float m_CharaShadowBias;
    float m_BGShadowBias;
    float m_AngleThreshold;
    float m_Padding;
  } g_ShadowBiasParameter : packoffset(c0);

}

cbuffer g_OmniShadowParam : register(b5)
{

  struct
  {
    row_major float4x4 m_ViewProjectionMatrix[4];
    float4 m_Resolution;
    float4 m_ShadowTexCoordMinMax[4];
  } g_OmniShadowParam[2] : packoffset(c0);

}

SamplerState g_SamplerDepth_S_s : register(s0);
SamplerState g_SamplerOcclusion_S_s : register(s1);
SamplerState g_SamplerGBuffer_S_s : register(s2);
SamplerState g_SamplerGBuffer1_S_s : register(s3);
SamplerState g_SamplerGBuffer2_S_s : register(s4);
SamplerState g_SamplerGBuffer3_S_s : register(s5);
SamplerState g_SamplerGBuffer4_S_s : register(s6);
SamplerState g_SamplerAttenuation_S_s : register(s7);
SamplerState g_SamplerLight_S_s : register(s9);
SamplerComparisonState g_SamplerOmniShadowStatic_S_s : register(s8);
Texture2D<float4> g_SamplerDepth_T : register(t0);
Texture2D<float4> g_SamplerOcclusion_T : register(t1);
StructuredBuffer<ShaderTypeParameter> g_ShaderTypeParameter : register(t2);
Texture2D<float4> g_SamplerGBuffer_T : register(t3);
Texture2D<float4> g_SamplerGBuffer1_T : register(t4);
Texture2D<float4> g_SamplerGBuffer2_T : register(t5);
Texture2D<float4> g_SamplerGBuffer3_T : register(t6);
Texture2D<float4> g_SamplerGBuffer4_T : register(t7);
Texture2D<float4> g_SamplerAttenuation_T : register(t8);
Texture2D<float4> g_SamplerOmniShadowStatic_T : register(t9);
Texture2D<float4> g_SamplerLight_T : register(t10);


// 3Dmigoto declarations
#define cmp -


void LightMain(
  float4 v0 : SV_POSITION0,
  out float4 o0 : SV_TARGET0,
  out float4 o1 : SV_TARGET1) {
  float4 r0,r1,r2,r3,r4,r5,r6,r7,r8,r9,r10,r11,r12,r13;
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
  r2.x = dot(g_LightParam.m_PlaneInversMatrix._m00_m01_m02_m03, r1.xyzw);
  r2.y = dot(g_LightParam.m_PlaneInversMatrix._m10_m11_m12_m13, r1.xyzw);
  r0.z = dot(g_LightParam.m_PlaneInversMatrix._m20_m21_m22_m23, r1.xyzw);
  r0.w = cmp(r0.z < 0);
  if (r0.w != 0) discard;
  r0.z = -r0.z / g_LightParam.m_PlaneRayDirection.z;
  r3.xyz = g_LightParam.m_PlaneRayDirection.xyz * r0.zzz;
  r0.zw = g_LightParam.m_PlaneRayDirection.xy * r0.zz + r2.xy;
  r1.w = dot(r3.xyz, r3.xyz);
  r1.w = sqrt(r1.w);
  r2.x = g_LightParam.m_ClipMin.z + -r1.w;
  r2.x = cmp(r2.x < 0);
  if (r2.x != 0) discard;
  r2.xyz = -g_LightParam.m_Direction.xyz * r1.www;
  r1.w = cmp(0 >= g_LightDrawParam.SemiTransparency);
  if (r1.w != 0) {
    r3.xyzw = g_SamplerGBuffer_T.SampleLevel(g_SamplerGBuffer_S_s, r0.xy, 0).xyzw;
    r1.w = g_SamplerGBuffer1_T.SampleLevel(g_SamplerGBuffer1_S_s, r0.xy, 0).x;
    r4.xyzw = g_SamplerGBuffer4_T.SampleLevel(g_SamplerGBuffer4_S_s, r0.xy, 0).xyzw;
    r2.w = r3.w * 255 + 0.5;
    r2.w = (uint)r2.w;
    r3.w = g_ShaderTypeParameter[r2.w].LightingType;
    r5.x = g_ShaderTypeParameter[r2.w].FurLength;
    r2.w = (uint)r2.w >> 5;
    r2.w = cmp((int)r2.w == 1);
    r3.w = cmp((int)r3.w == 1);
    r5.x = cmp(0 < r5.x);
    r3.w = (int)r3.w | (int)r5.x;
    r5.xyz = float3(-0.5,-0.5,-0.5) + r3.xyz;
    r6.xyz = float3(-0.5,-0.5,-0.5) + r4.xyz;
    r5.w = 0.5 * g_ShadowBiasParameter.m_CharaShadowBias;
    r6.w = g_ShadowBiasParameter.m_CharaShadowBias;
    r3.xyzw = r3.wwww ? r5.xyzw : r6.xyzw;
    r4.x = cmp(0 < r4.w);
    r1.w = cmp(r1.w >= 1);
    r1.w = (int)r1.w | (int)r4.x;
    r5.w = 0.5 * g_ShadowBiasParameter.m_BGShadowBias;
    r6.w = g_ShadowBiasParameter.m_BGShadowBias;
    r4.xyzw = r1.wwww ? r5.xyzw : r6.xyzw;
    r3.xyzw = r2.wwww ? r3.wxyz : r4.wxyz;
    r4.x = dot(g_CameraParameter.m_ViewMatrix._m00_m01_m02, r3.yzw);
    r4.y = dot(g_CameraParameter.m_ViewMatrix._m10_m11_m12, r3.yzw);
    r4.z = dot(g_CameraParameter.m_ViewMatrix._m20_m21_m22, r3.yzw);
    r1.w = dot(r4.xyz, r4.xyz);
    r1.w = rsqrt(r1.w);
    r3.yzw = r4.xyz * r1.www;
  } else {
    r3.xyzw = float4(0,0,0,0);
  }
  r1.w = dot(r3.yzw, -g_LightParam.m_Direction.xyz);
  r1.w = saturate(abs(r1.w) / g_ShadowBiasParameter.m_AngleThreshold);
  r1.w = 1 + -r1.w;
  r1.w = r3.x * r1.w;
  r3.xyz = r1.www * r3.yzw + r1.xyz;
  r3.w = 1;
  r4.x = dot(g_OmniShadowParam[0].m_ViewProjectionMatrix[0]._m00_m01_m02_m03, r3.xyzw);
  r4.y = dot(g_OmniShadowParam[0].m_ViewProjectionMatrix[0]._m10_m11_m12_m13, r3.xyzw);
  r4.z = dot(g_OmniShadowParam[0].m_ViewProjectionMatrix[0]._m20_m21_m22_m23, r3.xyzw);
  r1.w = dot(g_OmniShadowParam[0].m_ViewProjectionMatrix[0]._m30_m31_m32_m33, r3.xyzw);
  r3.xyz = r4.zxy / r1.www;
  r3.x = saturate(r3.x);
  r1.w = g_SamplerOmniShadowStatic_T.SampleCmpLevelZero(g_SamplerOmniShadowStatic_S_s, r3.yz, r3.x).x;
  r2.w = 1 + -r1.w;
  r1.w = saturate(g_LightParam.m_LightFadeValueStatic * r2.w + r1.w);
  r3.xyzw = g_SamplerGBuffer_T.SampleLevel(g_SamplerGBuffer_S_s, r0.xy, 0).xyzw;
  r2.w = r3.w * 255 + 0.5;
  r2.w = (uint)r2.w;
  r2.w = (uint)r2.w >> 5;
  r2.w = cmp((int)r2.w == 1);
  r4.x = g_SamplerGBuffer3_T.SampleLevel(g_SamplerGBuffer3_S_s, r0.xy, 0).w;
  r2.w = r2.w ? 0 : 1;
  r2.w = r4.x * r2.w;
  r4.x = g_SamplerOcclusion_T.Sample(g_SamplerOcclusion_S_s, r0.xy).x;
  r2.w = min(1, r2.w);
  r4.x = -1 + r4.x;
  r2.w = r2.w * r4.x + 1;
  r1.w = min(r2.w, r1.w);
  r2.w = -0.00100000005 + r1.w;
  r2.w = cmp(r2.w < 0);
  if (r2.w != 0) discard;
  r2.x = dot(r2.xyz, r2.xyz);
  r4.x = g_LightParam.m_Attenuation.z * r2.x;
  r2.y = -r2.x * g_LightParam.m_Attenuation.z + 1;
  r2.y = cmp(r2.y < 0);
  if (r2.y != 0) discard;
  r2.y = rsqrt(r2.x);
  r2.y = g_LightParam.m_Attenuation.w * r2.y;
  r2.x = r2.y / r2.x;
  r4.y = 0;
  r2.y = g_SamplerAttenuation_T.Sample(g_SamplerAttenuation_S_s, r4.xy).x;
  r2.x = saturate(r2.x * r2.y);
  r1.w = r2.x * r1.w;
  r2.xyz = float3(-0.5,-0.5,-0.5) + r3.xyz;
  r3.x = dot(g_CameraParameter.m_ViewMatrix._m00_m01_m02, r2.xyz);
  r3.y = dot(g_CameraParameter.m_ViewMatrix._m10_m11_m12, r2.xyz);
  r3.z = dot(g_CameraParameter.m_ViewMatrix._m20_m21_m22, r2.xyz);
  r2.x = dot(r3.xyz, r3.xyz);
  r2.x = rsqrt(r2.x);
  r2.xyz = r3.xyz * r2.xxx;
  r4.xyzw = g_SamplerGBuffer1_T.SampleLevel(g_SamplerGBuffer1_S_s, r0.xy, 0).xyzw;
  r2.w = r4.x + -r3.w;
  r2.w = g_LightDrawParam.SemiTransparency * r2.w + r3.w;
  r2.w = r2.w * 255 + 0.5;
  r2.w = (uint)r2.w;
  r3.x = 1 + -r4.x;
  r3.x = g_LightDrawParam.SemiTransparency * r3.x + r4.x;
  r3.y = g_ShaderTypeParameter[r2.w].LightingType;
  r3.z = g_ShaderTypeParameter[r2.w].SubSurfaceWidth;
  r3.w = g_ShaderTypeParameter[r2.w].BackScatterPower;
  r5.x = g_ShaderTypeParameter[r2.w].UseSubSurfaceRate;
  r5.y = g_ShaderTypeParameter[r2.w].HairScatterColorShift;
  r5.z = g_ShaderTypeParameter[r2.w].HairSpecularShift.x;
  r5.w = g_ShaderTypeParameter[r2.w].HairSpecularShift.y;
  r6.x = g_ShaderTypeParameter[r2.w].HairSpecularShift.z;
  r6.y = g_ShaderTypeParameter[r2.w].FurLength;
  r6.z = g_ShaderTypeParameter[r2.w].HairRoughnessOffsetRate.x;
  r6.w = g_ShaderTypeParameter[r2.w].HairRoughnessOffsetRate.y;
  r3.x = cmp(0 < r3.x);
  r4.x = cmp((int)r3.y == 2);
  if (r4.x == 0) {
    r2.w = (uint)r2.w >> 5;
    r2.w = cmp((int)r2.w == 1);
    r7.xy = r4.zz * float2(-0.100000001,-0.100000001) + float2(0.400000006,0.479999989);
    r7.y = cmp(r7.y < r4.y);
    r7.zw = float2(-0.0799999982,-0.200000003) + r4.yw;
    r7.z = max(0.100000001, r7.z);
    r7.x = r7.y ? r7.x : r7.z;
    r7.y = saturate(1.25 * r7.w);
    r7.x = r7.x + -r4.y;
    r7.x = r7.y * r7.x + r4.y;
    r7.z = 0.200000003 + -r4.y;
    r7.y = r7.y * r7.z + r4.y;
    r2.w = r2.w ? r7.x : r7.y;
    r7.xyz = g_SamplerGBuffer2_T.SampleLevel(g_SamplerGBuffer2_S_s, r0.xy, 0).xyz;
    r8.xyz = r7.xyz * r7.xyz;
    r6.y = cmp(0 < r6.y);
    r9.xy = cmp(float2(0,0) < r3.wz);
    r3.z = (int)r6.y | (int)r9.x;
    r5.x = cmp(0 < r5.x);
    r10.z = r5.x ? 0 : r4.z;
    r10.y = r4.z;
    r10.xw = float2(0,1);
    r9.xz = r3.zz ? r10.yx : r10.wz;
    r3.y = cmp((int)r3.y == 1);
    r3.z = (int)r6.y | (int)r3.y;
    if (r3.z != 0) {
      r10.xyz = g_SamplerGBuffer4_T.SampleLevel(g_SamplerGBuffer4_S_s, r0.xy, 0).xyz;
      r10.xyz = r10.xyz * float3(2,2,2) + float3(-1,-1,-1);
      r0.x = dot(r10.xyz, r10.xyz);
      r0.x = rsqrt(r0.x);
      r10.xyz = r10.xyz * r0.xxx;
      r8.xyz = r8.xyz * r5.yyy;
    } else {
      r10.xyz = float3(0,0,0);
      r3.y = 0;
    }
    r0.x = r9.y ? 1.000000 : 0;
    r7.xyz = r7.xyz * r7.xyz + float3(-0.0399999991,-0.0399999991,-0.0399999991);
    r7.xyz = r9.zzz * r7.xyz + float3(0.0399999991,0.0399999991,0.0399999991);
  } else {
    r10.xyz = float3(0,0,0);
    r8.xyz = float3(1,1,1);
    r7.xyz = float3(1,1,1);
    r9.x = 1;
    r0.x = 0;
    r2.w = 1;
    r3.y = 0;
  }
  r5.xy = r0.zw * g_LightParam.m_ShadowTexMask.xy + float2(0.5,0.5);
  r0.yz = -r0.zw * g_LightParam.m_ShadowTexMask.xy + float2(0.5,0.5);
  r5.xy = min(r5.xy, r0.yz);
  r5.xy = saturate(g_LightParam.m_PlaneFadeScale.xy * r5.xy);
  r0.w = min(r5.x, r5.y);
  r0.w = r0.w * r0.w;
  r0.w = r1.w * r0.w;
  r1.w = saturate(dot(r2.xyz, -g_LightParam.m_Direction.xyz));
  r3.z = cmp(0 < r0.w);
  r3.x = r3.z ? r3.x : 0;
  r3.z = cmp(0 < r1.w);
  r3.x = r3.z ? r3.x : 0;
  if (r3.x != 0) {
    r3.x = dot(-r1.xyz, -r1.xyz);
    r3.x = rsqrt(r3.x);
    r9.yzw = r3.xxx * -r1.xyz;
    if (r4.x != 0) {
      r3.z = max(0.00200000009, r4.y);
      r3.z = min(0.99000001, r3.z);
      r3.z = log2(r3.z);
      r4.y = -15 * r3.z;
      r4.z = r4.w * r4.w;
      r3.z = -r3.z * -15 + 10;
      r3.z = r4.z * r3.z + r4.y;
      r3.z = r4.x ? r3.z : 1;
      r4.y = 1 + -r1.w;
      r4.z = dot(-r9.yzw, r2.xyz);
      r4.z = r4.z + r4.z;
      r11.xyz = r2.xyz * -r4.zzz + -r9.yzw;
      r4.z = saturate(dot(r11.xyz, -g_LightParam.m_Direction.xyz));
      r4.z = log2(r4.z);
      r3.z = r4.z * r3.z;
      r3.z = exp2(r3.z);
      r4.y = r4.y * r4.y;
      r4.y = r4.y * -3 + 3;
      r4.y = min(1, r4.y);
      r4.yzw = r4.yyy * r3.zzz;
    } else {
      if (r3.y != 0) {
        r3.y = 1 + -r9.x;
        r3.z = r3.y * r3.w;
        r5.x = saturate(dot(r10.xyz, r9.yzw));
        r5.y = dot(r9.yzw, -g_LightParam.m_Direction.xyz);
        r6.y = dot(r10.xyz, -g_LightParam.m_Direction.xyz);
        r7.w = r5.x * -0.156582996 + 1.57079637;
        r8.w = 1 + -r5.x;
        r8.w = sqrt(r8.w);
        r7.w = -r7.w * r8.w + 1.57079637;
        r8.w = abs(r6.y) * -0.156582996 + 1.57079637;
        r9.x = 1 + -abs(r6.y);
        r9.x = sqrt(r9.x);
        r10.w = r9.x * r8.w;
        r11.x = cmp(r6.y >= 0);
        r8.w = -r8.w * r9.x + 3.14159274;
        r8.w = r11.x ? r10.w : r8.w;
        r8.w = 1.57079637 + -r8.w;
        r7.w = -r8.w + r7.w;
        r7.w = 0.5 * abs(r7.w);
        r7.w = cos(r7.w);
        r11.xyz = -r6.yyy * r10.xyz + -g_LightParam.m_Direction.xyz;
        r10.xyz = -r5.xxx * r10.xyz + r9.yzw;
        r8.w = dot(r11.xyz, r10.xyz);
        r9.x = dot(r11.xyz, r11.xyz);
        r10.x = dot(r10.xyz, r10.xyz);
        r9.x = r9.x * r10.x + 9.99999975e-005;
        r9.x = rsqrt(r9.x);
        r8.w = r9.x * r8.w;
        r10.xyz = r8.www * float3(0.5,-3.6500001,17) + float3(0.5,-3.98000002,-16.7800007);
        r10.x = saturate(r10.x);
        r9.x = sqrt(r10.x);
        r10.xw = float2(1.19000006,0.800000012) / r7.ww;
        r10.x = r7.w * 0.360000014 + r10.x;
        r11.x = r2.w * r2.w;
        r11.y = 1 + -r2.w;
        r6.zw = r6.zw * r11.yy + r2.ww;
        r6.zw = r6.zw * r6.zw;
        sincos(r5.z, r12.x, r13.x);
        r5.z = r12.x + r12.x;
        r11.y = r13.x * r9.x;
        r11.z = -r5.x * r5.x + 1;
        r11.z = sqrt(r11.z);
        r11.w = r12.x * r5.x;
        r11.y = r11.y * r11.z + r11.w;
        r11.x = r11.x * r9.x;
        r11.xz = float2(1.41421354,3.54490781) * r11.xx;
        r5.x = r6.y + r5.x;
        r5.z = -r5.z * r11.y + r5.x;
        r5.z = r5.z * r5.z;
        r5.z = -0.5 * r5.z;
        r6.y = r11.x * r11.x;
        r5.z = r5.z / r6.y;
        r5.z = 1.44269502 * r5.z;
        r5.z = exp2(r5.z);
        r5.z = r5.z / r11.z;
        r5.z = r5.z * r9.x;
        r6.y = saturate(r5.y * 0.5 + 0.5);
        r6.y = sqrt(r6.y);
        r6.y = 1 + -r6.y;
        r11.x = r6.y * r6.y;
        r11.x = r11.x * r11.x;
        r6.y = r11.x * r6.y;
        r6.y = r6.y * 0.953479409 + 0.0465205684;
        r5.z = r6.y * r5.z;
        r5.y = saturate(-r5.y);
        r3.y = r3.y * r3.w + -1;
        r3.y = r5.y * r3.y + 1;
        r3.w = r5.x + -r5.w;
        r3.w = r3.w * r3.w;
        r3.w = -0.5 * r3.w;
        r5.yw = r6.zw * r6.zw;
        r3.w = r3.w / r5.y;
        r3.w = 1.44269502 * r3.w;
        r3.w = exp2(r3.w);
        r6.yz = float2(2.50662827,2.50662827) * r6.zw;
        r3.w = r3.w / r6.y;
        r5.y = 1 / r10.x;
        r6.y = -r8.w * 0.800000012 + 0.600000024;
        r6.y = r5.y * r6.y + 1;
        r6.y = r9.x * r6.y;
        r6.w = -r6.y * r6.y + 1;
        r6.w = max(0, r6.w);
        r6.w = sqrt(r6.w);
        r6.w = -r7.w * r6.w + 1;
        r8.w = r6.w * r6.w;
        r8.w = r8.w * r8.w;
        r6.w = r8.w * r6.w;
        r6.w = min(1, r6.w);
        r6.w = r6.w * 0.953479409 + 0.0465205684;
        r6.w = 1 + -r6.w;
        r6.w = r6.w * r6.w;
        r5.y = r6.y * r5.y;
        r5.y = -r5.y * r5.y + 1;
        r5.y = sqrt(r5.y);
        r5.yz = float2(0.5,0.25) * r5.yz;
        r5.y = r5.y / r7.w;
        r8.xyz = log2(abs(r8.xyz));
        r11.xyz = r8.xyz * r5.yyy;
        r11.xyz = exp2(r11.xyz);
        r11.xyz = min(float3(1,1,1), r11.xyz);
        r10.xy = float2(1.44269502,1.44269502) * r10.yz;
        r10.xy = exp2(r10.xy);
        r3.w = r10.x * r3.w;
        r3.w = r3.w * r6.w;
        r11.xyz = r3.www * r11.xyz;
        r11.xyz = r11.xyz * r3.zzz;
        r3.yzw = r5.zzz * r3.yyy + r11.xyz;
        r5.x = r5.x + -r6.x;
        r5.x = r5.x * r5.x;
        r5.x = -0.5 * r5.x;
        r5.x = r5.x / r5.w;
        r5.x = 1.44269502 * r5.x;
        r5.x = exp2(r5.x);
        r5.x = r5.x / r6.z;
        r5.y = -r7.w * 0.5 + 1;
        r5.z = r5.y * r5.y;
        r5.z = r5.z * r5.z;
        r5.y = r5.z * r5.y;
        r5.y = min(1, r5.y);
        r5.y = r5.y * 0.953479409 + 0.0465205684;
        r5.z = 1 + -r5.y;
        r5.z = r5.z * r5.z;
        r5.y = r5.z * r5.y;
        r6.xyz = r10.www * r8.xyz;
        r6.xyz = exp2(r6.xyz);
        r6.xyz = min(float3(1,1,1), r6.xyz);
        r5.x = r5.x * r10.y;
        r5.x = r5.x * r5.y;
        r3.yzw = r5.xxx * r6.xyz + r3.yzw;
        r4.yzw = min(float3(0,0,0), -r3.yzw);
        r4.yzw = -r4.yzw;
      } else {
        r3.y = cmp(0 < r0.x);
        if (r3.y != 0) {
          r3.y = dot(r2.xyz, r9.yzw);
          r5.xyz = -r1.xyz * r3.xxx + -g_LightParam.m_Direction.xyz;
          r3.z = dot(r5.xyz, r5.xyz);
          r3.z = rsqrt(r3.z);
          r5.xyz = r5.xyz * r3.zzz;
          r3.z = saturate(dot(r9.yzw, r5.xyz));
          r6.xyz = float3(1,1,1) + -r7.xyz;
          r3.z = 1 + -r3.z;
          r3.w = r3.z * r3.z;
          r3.w = r3.w * r3.w;
          r3.z = r3.w * r3.z;
          r6.xyz = r6.xyz * r3.zzz + r7.xyz;
          r3.z = saturate(dot(r2.xyz, r5.xyz));
          r3.w = r2.w * r2.w;
          r3.w = max(0.00100000005, r3.w);
          r5.x = r3.w * r3.w;
          r5.y = max(0.00100000005, r5.x);
          r3.z = r3.z * r3.z;
          r5.z = r3.w * r3.w + -1;
          r5.z = r3.z * r5.z + 1;
          r5.z = r5.z * r5.z;
          r5.z = 3.14159274 * r5.z;
          r5.z = rcp(r5.z);
          r5.x = r5.x * r5.z;
          r5.z = r5.y * r5.y;
          r5.y = r5.y * r5.y + -1;
          r3.z = r3.z * r5.y + 1;
          r3.z = r3.z * r3.z;
          r3.z = 3.14159274 * r3.z;
          r3.z = rcp(r3.z);
          r3.z = r5.z * r3.z;
          r5.y = 1 + r2.w;
          r5.y = r5.y * r5.y;
          r5.z = 0.125 * r5.y;
          r5.y = -r5.y * 0.125 + 1;
          r5.w = r1.w * r5.y + r5.z;
          r5.w = rcp(r5.w);
          r5.w = r5.w * r1.w;
          r5.y = abs(r3.y) * r5.y + r5.z;
          r5.y = rcp(r5.y);
          r5.y = r5.y * abs(r3.y);
          r5.y = r5.w * r5.y;
          r3.w = 1 + r3.w;
          r3.w = r3.w * r3.w;
          r5.z = 0.125 * r3.w;
          r3.w = -r3.w * 0.125 + 1;
          r5.w = r1.w * r3.w + r5.z;
          r5.w = rcp(r5.w);
          r5.w = r5.w * r1.w;
          r3.w = abs(r3.y) * r3.w + r5.z;
          r3.w = rcp(r3.w);
          r3.w = abs(r3.y) * r3.w;
          r3.w = r5.w * r3.w;
          r0.x = r0.x * -0.150000006 + 1;
          r3.z = r3.z * r3.w;
          r3.w = r5.x * r5.y + -r3.z;
          r0.x = r0.x * r3.w + r3.z;
          r5.xyz = r6.xyz * r0.xxx;
          r0.x = abs(r3.y) * r1.w;
          r0.x = r0.x * 4 + 9.99999994e-009;
          r0.x = rcp(r0.x);
          r4.yzw = r5.xyz * r0.xxx;
        } else {
          r0.x = dot(r2.xyz, r9.yzw);
          r1.xyz = -r1.xyz * r3.xxx + -g_LightParam.m_Direction.xyz;
          r3.x = dot(r1.xyz, r1.xyz);
          r3.x = rsqrt(r3.x);
          r1.xyz = r3.xxx * r1.xyz;
          r3.x = saturate(dot(r9.yzw, r1.xyz));
          r3.yzw = float3(1,1,1) + -r7.xyz;
          r3.x = 1 + -r3.x;
          r5.x = r3.x * r3.x;
          r5.x = r5.x * r5.x;
          r3.x = r5.x * r3.x;
          r3.xyz = r3.yzw * r3.xxx + r7.xyz;
          r3.w = r1.w * abs(r0.x);
          r1.x = saturate(dot(r2.xyz, r1.xyz));
          r1.y = r2.w * r2.w;
          r1.y = max(0.00100000005, r1.y);
          r1.z = r1.y * r1.y;
          r1.x = r1.x * r1.x;
          r1.y = r1.y * r1.y + -1;
          r1.x = r1.x * r1.y + 1;
          r1.x = r1.x * r1.x;
          r1.x = 3.14159274 * r1.x;
          r1.x = rcp(r1.x);
          r1.y = 1 + r2.w;
          r1.xy = r1.zy * r1.xy;
          r1.z = 0.125 * r1.y;
          r1.y = -r1.y * 0.125 + 1;
          r2.x = r1.w * r1.y + r1.z;
          r2.x = rcp(r2.x);
          r2.x = r2.x * r1.w;
          r1.y = abs(r0.x) * r1.y + r1.z;
          r1.y = rcp(r1.y);
          r0.x = r1.y * abs(r0.x);
          r0.x = r2.x * r0.x;
          r1.xyz = r3.xyz * r1.xxx;
          r1.xyz = r1.xyz * r0.xxx;
          r0.x = 4 * r3.w;
          r0.x = rcp(r0.x);
          r1.xyz = r1.xyz * r0.xxx;
          r0.x = cmp(0 >= r3.w);
          r4.yzw = r0.xxx ? float3(0,0,0) : r1.xyz;
        }
      }
    }
    r0.x = 3.14159274 * r1.w;
    r1.x = r4.x ? 1.000000 : 0;
    r1.y = -r1.w * 3.14159274 + 1;
    r0.x = r1.x * r1.y + r0.x;
    r0.x = r0.x * r0.w;
    r1.xyz = r4.yzw * r0.xxx;
    r1.xyz = min(float3(100,100,100), r1.xyz);
  } else {
    r1.xyz = float3(0,0,0);
  }
  r0.x = r1.w * r0.w;
  r2.xyz = g_LightParam.m_DiffuseColor.xyz * r0.xxx;
  r3.xyz = g_LightParam.m_SpecularColor.xyz * r1.xyz;
  r0.x = r1.x + r1.y;
  r0.x = r0.x + r1.z;
  o1.w = 0.333333343 * r0.x;
  r0.xyz = g_SamplerLight_T.Sample(g_SamplerLight_S_s, r0.yz).xyz;
  r0.xyz = r0.xyz * r0.xyz;
  o0.xyz = r2.xyz * r0.xyz;
  o1.xyz = r3.xyz * r0.xyz;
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
  o0.xyz *= PointLightBrdfScale(n, pos, -g_LightParam.m_Direction.xyz, uv);
  // mod: contact shadows (diffuse + specular)
  [branch]
  if (any(o0.xyz > 0.f) || any(o1.xyz > 0.f)) {
    float contact = ScreenSpaceShadowLight(v0.xy, pos, n, -g_LightParam.m_Direction.xyz, true);
    o0.xyz *= contact;
    o1 *= contact;
  }
}
