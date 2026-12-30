#include "./diffuse_brdf.hlsli"
// Sun light (light pre-pass). Diffuse N.L replaced by the selected diffuse BRDF, see diffuse_brdf.hlsli.
// ---- Created with 3Dmigoto v1.3.16 on Fri Nov 27 15:06:18 2026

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

cbuffer g_CloudShadowMatrix : register(b4)
{
  row_major float4x4 g_CloudShadowMatrix : packoffset(c0);
}

cbuffer g_DirectionalShadowParameter : register(b5)
{

  struct
  {
    row_major float4x4 m_ShadowProjectionMatrix;
    float4 m_ShadowDistance;
    float4 m_ShadowMapParameter;
  } g_DirectionalShadowParameter : packoffset(c0);

}

cbuffer g_UnderWaterParam : register(b6)
{

  struct
  {
    float4 m_ViewSpaceWaterPlane;
    float4 m_ViewSpaceHeightAttenuationPlane;
    float4 m_Param;
    float4 m_UvScroll;
    float4 m_UvSize;
  } g_UnderWaterParam : packoffset(c0);

}

SamplerState g_SamplerDepth_S_s : register(s0);
SamplerState g_SamplerSubsurfaceKernel_S_s : register(s1);
SamplerState g_SamplerGBuffer_S_s : register(s2);
SamplerState g_SamplerGBuffer1_S_s : register(s3);
SamplerState g_SamplerGBuffer2_S_s : register(s4);
SamplerState g_SamplerGBuffer4_S_s : register(s5);
SamplerState g_CloudShadowSampler_S_s : register(s6);
SamplerState g_SamplerShadowMask_S_s : register(s7);
SamplerState g_SamplerCaustics_S_s : register(s8);
Texture2D<float4> g_SamplerDepth_T : register(t0);
Texture2D<float4> g_SamplerSubsurfaceKernel_T : register(t1);
StructuredBuffer<ShaderTypeParameter> g_ShaderTypeParameter : register(t2);
Texture2D<float4> g_SamplerGBuffer_T : register(t3);
Texture2D<float4> g_SamplerGBuffer1_T : register(t4);
Texture2D<float4> g_SamplerGBuffer2_T : register(t5);
Texture2D<float4> g_SamplerGBuffer4_T : register(t6);
Texture2D<float4> g_CloudShadowSampler_T : register(t7);
Texture2D<float4> g_SamplerShadowMask_T : register(t8);
Texture2D<float4> g_SamplerCaustics_T : register(t9);


// 3Dmigoto declarations
#define cmp -
#include "./screen_space_shadows.hlsli"
#include "./parallax_sun_shadow.hlsli"


void main(
  float4 v0 : SV_POSITION0,
  out float4 o0 : SV_TARGET0,
  out float4 o1 : SV_TARGET1)
{
  float4 r0,r1,r2,r3,r4,r5,r6,r7,r8,r9,r10,r11,r12,r13,r14;
  uint4 bitmask, uiDest;
  float4 fDest;

  // Diffuse BRDF inputs (mod): roughness (G-buffer 1 .y) and base color (G-buffer 2, squared like the game).
  float2 brdf_uv = v0.xy * g_CommonParameter.m_RenderTarget.xy + g_CommonParameter.m_RenderTarget.zw;
  float brdf_roughness = g_SamplerGBuffer1_T.SampleLevel(g_SamplerGBuffer1_S_s, brdf_uv, 0).y;
  float3 brdf_albedo = g_SamplerGBuffer2_T.SampleLevel(g_SamplerGBuffer2_S_s, brdf_uv, 0).xyz;
  brdf_albedo *= brdf_albedo;
  float3 brdf_factor = 0;
  bool brdf_set = false;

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
  r3.xyzw = g_SamplerGBuffer1_T.SampleLevel(g_SamplerGBuffer1_S_s, r0.xy, 0).xyzw;
  r0.z = r3.x + -r1.w;
  r0.z = g_LightDrawParam.SemiTransparency * r0.z + r1.w;
  r0.z = r0.z * 255 + 0.5;
  r0.z = (uint)r0.z;
  r4.x = g_ShaderTypeParameter[r0.z].LightingType;
  r4.y = g_ShaderTypeParameter[r0.z].SubSurfaceProfileID;
  r4.z = g_ShaderTypeParameter[r0.z].SubSurfaceWidth;
  r4.w = g_ShaderTypeParameter[r0.z].BackScatterPower;
  r5.x = g_ShaderTypeParameter[r0.z].UseSubSurfaceRate;
  r5.y = g_ShaderTypeParameter[r0.z].HairScatterColorShift;
  r5.z = g_ShaderTypeParameter[r0.z].HairSpecularShift.x;
  r5.w = g_ShaderTypeParameter[r0.z].HairSpecularShift.y;
  r6.x = g_ShaderTypeParameter[r0.z].HairSpecularShift.z;
  r6.y = g_ShaderTypeParameter[r0.z].FurLength;
  r6.z = g_ShaderTypeParameter[r0.z].HairRoughnessOffsetRate.x;
  r6.w = g_ShaderTypeParameter[r0.z].HairRoughnessOffsetRate.y;
  r7.xy = cmp((int2)r4.xx == int2(3,2));
  if (r7.y == 0) {
    r0.z = (uint)r0.z >> 5;
    r0.z = cmp((int)r0.z == 1);
    r7.zw = r3.zz * float2(-0.100000001,-0.100000001) + float2(0.400000006,0.479999989);
    r0.w = cmp(r7.w < r3.y);
    r8.xy = float2(-0.0799999982,-0.200000003) + r3.yw;
    r1.w = max(0.100000001, r8.x);
    r0.w = r0.w ? r7.z : r1.w;
    r1.w = saturate(1.25 * r8.y);
    r0.w = r0.w + -r3.y;
    r0.w = r1.w * r0.w + r3.y;
    r7.z = 0.200000003 + -r3.y;
    r1.w = r1.w * r7.z + r3.y;
    r0.z = r0.z ? r0.w : r1.w;
    r8.xyz = g_SamplerGBuffer2_T.SampleLevel(g_SamplerGBuffer2_S_s, r0.xy, 0).xyz;
    r9.xyz = r8.xyz * r8.xyz;
    r0.w = cmp(0 < r6.y);
    r7.zw = cmp(float2(0,0) < r4.wz);
    r1.w = (int)r0.w | (int)r7.z;
    r4.z = cmp(0 < r5.x);
    r10.z = r4.z ? 0 : r3.z;
    r10.y = r3.z;
    r10.xw = float2(0,1);
    r10.xy = r1.ww ? r10.yx : r10.wz;
    r1.w = cmp((int)r4.x == 1);
    r0.w = (int)r0.w | (int)r1.w;
    if (r0.w != 0) {
      r11.xyz = g_SamplerGBuffer4_T.SampleLevel(g_SamplerGBuffer4_S_s, r0.xy, 0).xyz;
      r11.xyz = r11.xyz * float3(2,2,2) + float3(-1,-1,-1);
      r0.w = dot(r11.xyz, r11.xyz);
      r0.w = rsqrt(r0.w);
      r11.xyz = r11.xyz * r0.www;
      r9.xyz = r9.xyz * r5.yyy;
    } else {
      r11.xyz = float3(0,0,0);
      r1.w = 0;
    }
    r0.w = r7.w ? 1.000000 : 0;
    r8.xyz = r8.xyz * r8.xyz + float3(-0.0399999991,-0.0399999991,-0.0399999991);
    r8.xyz = r10.yyy * r8.xyz + float3(0.0399999991,0.0399999991,0.0399999991);
  } else {
    r11.xyz = float3(0,0,0);
    r9.xyz = float3(1,1,1);
    r8.xyz = float3(1,1,1);
    r10.x = 1;
    r0.zw = float2(1,0);
    r1.w = 0;
  }
  r4.xz = g_LightParam.m_Attenuation.xy * r2.zz + g_LightParam.m_Attenuation.zz;
  r5.xy = r4.xz * r4.xz;
  r4.xz = r5.xy * r4.xz;
  r4.xz = max(g_LightParam.m_Attenuation.ww, r4.xz);
  r4.xz = min(float2(1,1), r4.xz);
  r2.w = 1;
  r3.z = dot(r2.xyzw, g_UnderWaterParam.m_ViewSpaceHeightAttenuationPlane.xyzw);
  r3.z = saturate(g_UnderWaterParam.m_Param.y * r3.z);
  r3.z = 1 + -r3.z;
  r5.x = dot(g_CameraParameter.m_InverseViewMatrix._m00_m01_m02_m03, r2.xyzw);
  r5.y = dot(g_CameraParameter.m_InverseViewMatrix._m20_m21_m22_m23, r2.xyzw);
  r12.xyzw = g_UnderWaterParam.m_UvScroll.xxyy * float4(1,1,-1,1) + r5.xyxy;
  r12.xyzw = g_UnderWaterParam.m_UvSize.xxyy * r12.xyzw;
  r5.x = g_SamplerCaustics_T.Sample(g_SamplerCaustics_S_s, r12.xy).x;
  r5.y = g_SamplerCaustics_T.Sample(g_SamplerCaustics_S_s, r12.zw).x;
  r5.x = r5.x + r5.y;
  r5.y = r5.x * r5.x;
  r5.y = r5.y * r5.y;
  r5.x = r5.x * r5.y;
  r5.x = g_UnderWaterParam.m_UvSize.z * r5.x;
  r5.x = r5.x * r3.z;
  r5.y = dot(r2.xyzw, g_UnderWaterParam.m_ViewSpaceWaterPlane.xyzw);
  r5.y = -0.5 + r5.y;
  r5.y = cmp(r5.y >= 0);
  r5.y = r5.y ? 1.000000 : 0;
  r5.x = r5.x * r5.y;
  r5.y = dot(r1.xyz, -g_UnderWaterParam.m_ViewSpaceWaterPlane.xyz);
  r5.y = -0.300000012 + r5.y;
  r5.y = max(0, r5.y);
  r5.x = r5.y * r5.x;
  r5.x = 1.42857146 * r5.x;
  r5.y = -g_UnderWaterParam.m_Param.z + -r2.z;
  r5.y = saturate(-r5.y * g_UnderWaterParam.m_Param.w + 1);
  r5.x = r5.x * r5.y + 1;
  r3.z = r5.x * r3.z;
  r4.xz = r4.xz * r3.zz;
  r3.z = cmp(0 < g_LightParam.m_LightFadeValueStatic);
  r5.x = dot(g_CloudShadowMatrix._m00_m01_m02_m03, r2.xyzw);
  r5.y = dot(g_CloudShadowMatrix._m10_m11_m12_m13, r2.xyzw);
  r2.w = dot(g_CloudShadowMatrix._m30_m31_m32_m33, r2.xyzw);
  r5.xy = r5.xy / r2.ww;
  r2.w = dot(r5.xy, r5.xy);
  r5.xy = r5.xy * float2(0.5,-0.5) + float2(0.5,-0.5);
  r12.xyzw = g_CloudShadowSampler_T.Sample(g_CloudShadowSampler_S_s, r5.xy).xyzw;
  r2.w = 10 * r2.w;
  r2.w = min(1, r2.w);
  r5.xy = r12.zw + -r12.xy;
  r5.xy = r2.ww * r5.xy + r12.xy;
  r5.xy = r3.zz ? r5.xy : float2(1,1);
  r0.x = g_SamplerShadowMask_T.Sample(g_SamplerShadowMask_S_s, r0.xy).x;
  r0.y = g_DirectionalShadowParameter.m_ShadowDistance.z + r2.z;
  r0.y = saturate(g_DirectionalShadowParameter.m_ShadowMapParameter.z * r0.y);
  r0.y = 1 + -r0.y;
  r0.y = r0.y * r0.y;
  r2.w = g_DirectionalShadowParameter.m_ShadowMapParameter.w + -r0.x;
  r0.y = r0.y * r2.w + r0.x;
  r0.x = min(r0.y, r0.x);
  r0.xy = r0.xx * r5.xy;
  r2.w = r0.x + r0.y;
  r2.w = cmp(0 < r2.w);
  r2.w = (int)r7.x | (int)r2.w;
  if (r2.w != 0) {
    r2.w = dot(-r2.xyz, -r2.xyz);
    r2.w = rsqrt(r2.w);
    r10.yzw = -r2.xyz * r2.www;
    r3.z = 1 + -r3.x;
    r3.x = g_LightDrawParam.SemiTransparency * r3.z + r3.x;
    r3.x = cmp(0 < r3.x);
    if (r0.x + r0.y > 0.f) r0.xy *= ScreenSpaceShadow(v0.xy, r2.xyz, r1.xyz, g_LightParam.m_Direction.xyz) * ParallaxSunVisibility(v0.xy);  // mod: contact and parallax shadows
    r12.xy = r0.xy * r0.xy;
    r12.z = saturate(dot(r1.xyz, g_LightParam.m_Direction.xyz));
    brdf_factor = DiffuseBrdfFactor(r1.xyz, r2.xyz, g_LightParam.m_Direction.xyz, brdf_roughness, brdf_albedo, r12.z);  // mod
    brdf_set = true;
    r13.xyz = -r2.xyz * r2.www + -g_LightParam.m_Direction.xyz;
    r13.xyz = r13.xyz * float3(0.5,0.5,0.5) + g_LightParam.m_Direction.xyz;
    r0.x = dot(r13.xyz, r13.xyz);
    r0.x = rsqrt(r0.x);
    r13.xyz = r13.xyz * r0.xxx;
    r0.y = saturate(dot(r1.xyz, r13.xyz));
    r0.x = max(0.0399999991, r12.y);
    r13.xyz = r7.xxx ? r13.xyz : g_LightParam.m_Direction.xyz;
    r0.xy = r7.xx ? r0.xy : r12.yz;
    r5.xy = cmp(float2(0,0) < r0.xy);
    r3.x = r3.x ? r5.x : 0;
    r3.x = r5.y ? r3.x : 0;
    if (r3.x != 0) {
      if (r7.y != 0) {
        r3.x = max(0.00200000009, r3.y);
        r3.x = min(0.99000001, r3.x);
        r3.x = log2(r3.x);
        r3.y = -15 * r3.x;
        r3.z = r3.w * r3.w;
        r3.x = -r3.x * -15 + 10;
        r3.x = r3.z * r3.x + r3.y;
        r3.x = r7.y ? r3.x : 1;
        r3.y = 1 + -r0.y;
        r3.z = dot(-r10.yzw, r1.xyz);
        r3.z = r3.z + r3.z;
        r7.xzw = r1.xyz * -r3.zzz + -r10.yzw;
        r3.z = saturate(dot(r7.xzw, r13.xyz));
        r3.z = log2(r3.z);
        r3.xy = r3.xy * r3.zy;
        r3.x = exp2(r3.x);
        r3.y = r3.y * -3 + 3;
        r3.y = min(1, r3.y);
        r3.xyz = r3.xxx * r3.yyy;
      } else {
        if (r1.w != 0) {
          r1.w = 1 + -r10.x;
          r3.w = r1.w * r4.w;
          r5.x = saturate(dot(r11.xyz, r10.yzw));
          r5.y = dot(r10.yzw, r13.xyz);
          r6.y = dot(r11.xyz, r13.xyz);
          r7.x = r5.x * -0.156582996 + 1.57079637;
          r7.z = 1 + -r5.x;
          r7.z = sqrt(r7.z);
          r7.x = -r7.x * r7.z + 1.57079637;
          r7.z = abs(r6.y) * -0.156582996 + 1.57079637;
          r7.w = 1 + -abs(r6.y);
          r7.w = sqrt(r7.w);
          r8.w = r7.z * r7.w;
          r9.w = cmp(r6.y >= 0);
          r7.z = -r7.z * r7.w + 3.14159274;
          r7.z = r9.w ? r8.w : r7.z;
          r7.z = 1.57079637 + -r7.z;
          r7.x = r7.x + -r7.z;
          r7.x = 0.5 * abs(r7.x);
          r7.x = cos(r7.x);
          r14.xyz = -r6.yyy * r11.xyz + r13.xyz;
          r11.xyz = -r5.xxx * r11.xyz + r10.yzw;
          r7.z = dot(r14.xyz, r11.xyz);
          r7.w = dot(r14.xyz, r14.xyz);
          r8.w = dot(r11.xyz, r11.xyz);
          r7.w = r7.w * r8.w + 9.99999975e-005;
          r7.w = rsqrt(r7.w);
          r7.z = r7.z * r7.w;
          r11.xyz = r7.zzz * float3(0.5,-3.6500001,17) + float3(0.5,-3.98000002,-16.7800007);
          r11.x = saturate(r11.x);
          r7.w = sqrt(r11.x);
          r11.xw = float2(1.19000006,0.800000012) / r7.xx;
          r8.w = r7.x * 0.360000014 + r11.x;
          r9.w = r0.z * r0.z;
          r11.x = 1 + -r0.z;
          r6.zw = r6.zw * r11.xx + r0.zz;
          r6.zw = r6.zw * r6.zw;
          sincos(r5.z, r11.x, r14.x);
          r5.z = r11.x + r11.x;
          r12.y = r14.x * r7.w;
          r12.w = -r5.x * r5.x + 1;
          r12.w = sqrt(r12.w);
          r11.x = r11.x * r5.x;
          r11.x = r12.y * r12.w + r11.x;
          r9.w = r9.w * r7.w;
          r12.yw = float2(1.41421354,3.54490781) * r9.ww;
          r5.x = r6.y + r5.x;
          r5.z = -r5.z * r11.x + r5.x;
          r5.z = r5.z * r5.z;
          r5.z = -0.5 * r5.z;
          r6.y = r12.y * r12.y;
          r5.z = r5.z / r6.y;
          r5.z = 1.44269502 * r5.z;
          r5.z = exp2(r5.z);
          r5.z = r5.z / r12.w;
          r5.z = r5.z * r7.w;
          r6.y = saturate(r5.y * 0.5 + 0.5);
          r6.y = sqrt(r6.y);
          r6.y = 1 + -r6.y;
          r9.w = r6.y * r6.y;
          r9.w = r9.w * r9.w;
          r6.y = r9.w * r6.y;
          r6.y = r6.y * 0.953479409 + 0.0465205684;
          r5.z = r6.y * r5.z;
          r5.y = saturate(-r5.y);
          r1.w = r1.w * r4.w + -1;
          r1.w = r5.y * r1.w + 1;
          r5.y = r5.x + -r5.w;
          r5.y = r5.y * r5.y;
          r5.yz = float2(-0.5,0.25) * r5.yz;
          r12.yw = r6.zw * r6.zw;
          r5.y = r5.y / r12.y;
          r5.y = 1.44269502 * r5.y;
          r5.y = exp2(r5.y);
          r6.yz = float2(2.50662827,2.50662827) * r6.zw;
          r5.y = r5.y / r6.y;
          r5.w = 1 / r8.w;
          r6.y = -r7.z * 0.800000012 + 0.600000024;
          r6.y = r5.w * r6.y + 1;
          r6.y = r7.w * r6.y;
          r6.w = -r6.y * r6.y + 1;
          r6.w = max(0, r6.w);
          r6.w = sqrt(r6.w);
          r6.w = -r7.x * r6.w + 1;
          r7.z = r6.w * r6.w;
          r7.z = r7.z * r7.z;
          r6.w = r7.z * r6.w;
          r6.w = min(1, r6.w);
          r6.w = r6.w * 0.953479409 + 0.0465205684;
          r6.w = 1 + -r6.w;
          r6.w = r6.w * r6.w;
          r5.w = r6.y * r5.w;
          r5.w = -r5.w * r5.w + 1;
          r5.w = sqrt(r5.w);
          r5.w = 0.5 * r5.w;
          r5.w = r5.w / r7.x;
          r9.xyz = log2(abs(r9.xyz));
          r14.xyz = r9.xyz * r5.www;
          r14.xyz = exp2(r14.xyz);
          r14.xyz = min(float3(1,1,1), r14.xyz);
          r7.zw = float2(1.44269502,1.44269502) * r11.yz;
          r7.zw = exp2(r7.zw);
          r5.y = r7.z * r5.y;
          r5.y = r5.y * r6.w;
          r11.xyz = r5.yyy * r14.xyz;
          r11.xyz = r11.xyz * r3.www;
          r5.yzw = r5.zzz * r1.www + r11.xyz;
          r1.w = r5.x + -r6.x;
          r1.w = r1.w * r1.w;
          r1.w = -0.5 * r1.w;
          r1.w = r1.w / r12.w;
          r1.w = 1.44269502 * r1.w;
          r1.w = exp2(r1.w);
          r1.w = r1.w / r6.z;
          r3.w = -r7.x * 0.5 + 1;
          r5.x = r3.w * r3.w;
          r5.x = r5.x * r5.x;
          r3.w = r5.x * r3.w;
          r3.w = min(1, r3.w);
          r3.w = r3.w * 0.953479409 + 0.0465205684;
          r5.x = 1 + -r3.w;
          r5.x = r5.x * r5.x;
          r3.w = r5.x * r3.w;
          r6.xyz = r11.www * r9.xyz;
          r6.xyz = exp2(r6.xyz);
          r6.xyz = min(float3(1,1,1), r6.xyz);
          r1.w = r1.w * r7.w;
          r1.w = r1.w * r3.w;
          r5.xyz = r1.www * r6.xyz + r5.yzw;
          r3.xyz = min(float3(0,0,0), -r5.xyz);
          r3.xyz = -r3.xyz;
        } else {
          r1.w = cmp(0 < r0.w);
          if (r1.w != 0) {
            r1.w = saturate(dot(r1.xyz, r13.xyz));
            r3.w = dot(r1.xyz, r10.yzw);
            r5.xyz = -r2.xyz * r2.www + r13.xyz;
            r5.w = dot(r5.xyz, r5.xyz);
            r5.w = rsqrt(r5.w);
            r5.xyz = r5.xyz * r5.www;
            r5.w = saturate(dot(r10.yzw, r5.xyz));
            r6.xyz = float3(1,1,1) + -r8.xyz;
            r5.w = 1 + -r5.w;
            r6.w = r5.w * r5.w;
            r6.w = r6.w * r6.w;
            r5.w = r6.w * r5.w;
            r6.xyz = r6.xyz * r5.www + r8.xyz;
            r5.x = saturate(dot(r1.xyz, r5.xyz));
            r5.y = r0.z * r0.z;
            r5.y = max(0.00100000005, r5.y);
            r5.z = r5.y * r5.y;
            r5.w = max(0.00100000005, r5.z);
            r5.x = r5.x * r5.x;
            r6.w = r5.y * r5.y + -1;
            r6.w = r5.x * r6.w + 1;
            r6.w = r6.w * r6.w;
            r6.w = 3.14159274 * r6.w;
            r6.w = rcp(r6.w);
            r5.z = r6.w * r5.z;
            r6.w = r5.w * r5.w;
            r5.w = r5.w * r5.w + -1;
            r5.x = r5.x * r5.w + 1;
            r5.x = r5.x * r5.x;
            r5.x = 3.14159274 * r5.x;
            r5.x = rcp(r5.x);
            r5.x = r6.w * r5.x;
            r5.w = 1 + r0.z;
            r5.w = r5.w * r5.w;
            r6.w = 0.125 * r5.w;
            r5.w = -r5.w * 0.125 + 1;
            r7.x = r1.w * r5.w + r6.w;
            r7.x = rcp(r7.x);
            r7.x = r7.x * r1.w;
            r5.w = abs(r3.w) * r5.w + r6.w;
            r5.w = rcp(r5.w);
            r5.w = r5.w * abs(r3.w);
            r5.w = r7.x * r5.w;
            r5.y = 1 + r5.y;
            r5.y = r5.y * r5.y;
            r6.w = 0.125 * r5.y;
            r5.y = -r5.y * 0.125 + 1;
            r7.x = r1.w * r5.y + r6.w;
            r7.x = rcp(r7.x);
            r7.x = r7.x * r1.w;
            r5.y = abs(r3.w) * r5.y + r6.w;
            r5.y = rcp(r5.y);
            r5.y = r5.y * abs(r3.w);
            r5.y = r7.x * r5.y;
            r0.w = r0.w * -0.150000006 + 1;
            r5.x = r5.x * r5.y;
            r5.y = r5.z * r5.w + -r5.x;
            r0.w = r0.w * r5.y + r5.x;
            r5.xyz = r6.xyz * r0.www;
            r0.w = abs(r3.w) * r1.w;
            r0.w = r0.w * 4 + 9.99999994e-009;
            r0.w = rcp(r0.w);
            r3.xyz = r5.xyz * r0.www;
          } else {
            r0.w = saturate(dot(r1.xyz, r13.xyz));
            r1.w = dot(r1.xyz, r10.yzw);
            r2.xyz = -r2.xyz * r2.www + r13.xyz;
            r2.w = dot(r2.xyz, r2.xyz);
            r2.w = rsqrt(r2.w);
            r2.xyz = r2.xyz * r2.www;
            r2.w = saturate(dot(r10.yzw, r2.xyz));
            r5.xyz = float3(1,1,1) + -r8.xyz;
            r2.w = 1 + -r2.w;
            r3.w = r2.w * r2.w;
            r3.w = r3.w * r3.w;
            r2.w = r3.w * r2.w;
            r5.xyz = r5.xyz * r2.www + r8.xyz;
            r2.w = abs(r1.w) * r0.w;
            r2.x = saturate(dot(r1.xyz, r2.xyz));
            r2.y = r0.z * r0.z;
            r2.y = max(0.00100000005, r2.y);
            r2.z = r2.y * r2.y;
            r2.x = r2.x * r2.x;
            r2.y = r2.y * r2.y + -1;
            r2.x = r2.x * r2.y + 1;
            r2.x = r2.x * r2.x;
            r2.x = 3.14159274 * r2.x;
            r2.x = rcp(r2.x);
            r2.x = r2.z * r2.x;
            r0.z = 1 + r0.z;
            r0.z = r0.z * r0.z;
            r2.y = 0.125 * r0.z;
            r0.z = -r0.z * 0.125 + 1;
            r2.z = r0.w * r0.z + r2.y;
            r2.z = rcp(r2.z);
            r0.w = r2.z * r0.w;
            r0.z = abs(r1.w) * r0.z + r2.y;
            r0.z = rcp(r0.z);
            r0.z = abs(r1.w) * r0.z;
            r0.z = r0.w * r0.z;
            r2.xyz = r5.xyz * r2.xxx;
            r2.xyz = r2.xyz * r0.zzz;
            r0.z = 4 * r2.w;
            r0.z = rcp(r0.z);
            r2.xyz = r2.xyz * r0.zzz;
            r0.z = cmp(0 >= r2.w);
            r3.xyz = r0.zzz ? float3(0,0,0) : r2.xyz;
          }
        }
      }
      r0.z = 3.14159274 * r0.y;
      r0.w = r7.y ? 1.000000 : 0;
      r0.y = -r0.y * 3.14159274 + 1;
      r0.y = r0.w * r0.y + r0.z;
      r0.x = r0.y * r0.x;
      r0.xyz = r3.xyz * r0.xxx;
      r0.xyz = min(float3(100,100,100), r0.xyz);
    } else {
      r0.xyz = float3(0,0,0);
    }
    r2.xyz = (brdf_set ? brdf_factor : r12.zzz) * r12.xxx;  // mod: diffuse BRDF
    r0.w = cmp(r10.x < 1);
    if (r0.w != 0) {
      r0.w = 4 * r10.x;
      r0.w = -r0.w * r0.w;
      r1.w = (uint)r4.y;
      r3.x = 0.015625 * r1.w;
      r3.yzw = float3(0.875,0.90625,0.9375);
      r5.xyz = g_SamplerSubsurfaceKernel_T.SampleLevel(g_SamplerSubsurfaceKernel_S_s, r3.yx, 0).xyz;
      r6.xyz = float3(40.0748634,10.304965,1.58537912) * r0.www;
      r6.xyz = exp2(r6.xyz);
      r7.xyz = g_SamplerSubsurfaceKernel_T.SampleLevel(g_SamplerSubsurfaceKernel_S_s, r3.zx, 0).xyz;
      r7.xyz = r7.xyz * r6.yyy;
      r5.xyz = r5.xyz * r6.xxx + r7.xyz;
      r3.xyz = g_SamplerSubsurfaceKernel_T.SampleLevel(g_SamplerSubsurfaceKernel_S_s, r3.wx, 0).xyz;
      r3.xyz = r3.xyz * r6.zzz + r5.xyz;
      r0.w = dot(r13.xyz, -r1.xyz);
      r0.w = saturate(0.300000012 + r0.w);
      r1.xyz = r3.xyz * r0.www;
      r1.xyz = r1.xyz * r12.xxx;
      r2.xyz = r1.xyz * r4.www + r2.zzz;
    }
    r1.xyz = g_LightParam.m_DiffuseColor.xyz * r2.xyz;
    r2.xyz = g_LightParam.m_SpecularColor.xyz * r0.xyz;
    r0.x = r0.x + r0.y;
    r0.x = r0.x + r0.z;
    r0.w = 0.333333343 * r0.x;
    r3.w = 1;
  } else {
    r1.xyz = float3(0,0,0);
    r3.w = 0;
    r2.xyz = float3(0,0,0);
    r0.w = 0;
  }
  r3.xyz = r1.xyz * r4.xxx;
  r0.xyz = r2.xyz * r4.zzz;
  o0.xyzw = r3.xyzw;
  o1.xyzw = r0.xyzw;
  return;
}