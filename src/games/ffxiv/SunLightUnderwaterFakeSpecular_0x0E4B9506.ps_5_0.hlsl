#include "./diffuse_brdf.hlsli"
// Sun light (light pre-pass). Diffuse N.L replaced by the selected diffuse BRDF, see diffuse_brdf.hlsli.
// ---- Created with 3Dmigoto v1.3.16 on Fri Nov 27 15:02:58 2026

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

cbuffer g_FakeSpecularParam : register(b6)
{

  struct
  {
    float3 m_Direction;
    float4 m_Color;
  } g_FakeSpecularParam[3] : packoffset(c0);

}

cbuffer g_UnderWaterParam : register(b7)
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
#include "./sun_fake_specular.hlsli"

#define cmp -
#include "./screen_space_shadows.hlsli"


void main(
  float4 v0 : SV_POSITION0,
  out float4 o0 : SV_TARGET0,
  out float4 o1 : SV_TARGET1)
{
  float4 r0,r1,r2,r3,r4,r5,r6,r7,r8,r9,r10,r11,r12,r13,r14,r15;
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
  r0.z = dot(-r2.xyz, -r2.xyz);
  r0.z = rsqrt(r0.z);
  r3.xyz = -r2.xyz * r0.zzz;
  r4.xyzw = g_SamplerGBuffer1_T.SampleLevel(g_SamplerGBuffer1_S_s, r0.xy, 0).xzyw;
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
  r3.w = max(0.00200000009, r4.z);
  r3.w = min(0.99000001, r3.w);
  r3.w = log2(r3.w);
  r8.z = -15 * r3.w;
  r8.w = r4.w * r4.w;
  r3.w = -r3.w * -15 + 10;
  r3.w = r8.w * r3.w + r8.z;
  r3.w = r8.y ? r3.w : 1;
  if (r8.y == 0) {
    r0.w = (uint)r0.w >> 5;
    r0.w = cmp((int)r0.w == 1);
    r8.zw = r4.yy * float2(-0.100000001,-0.100000001) + float2(0.400000006,0.479999989);
    r8.w = cmp(r8.w < r4.z);
    r9.xy = float2(-0.0799999982,-0.200000003) + r4.zw;
    r9.x = max(0.100000001, r9.x);
    r8.z = r8.w ? r8.z : r9.x;
    r8.w = saturate(1.25 * r9.y);
    r8.z = r8.z + -r4.z;
    r8.z = r8.w * r8.z + r4.z;
    r9.x = 0.200000003 + -r4.z;
    r8.w = r8.w * r9.x + r4.z;
    r0.w = r0.w ? r8.z : r8.w;
    r9.xyz = g_SamplerGBuffer2_T.SampleLevel(g_SamplerGBuffer2_S_s, r0.xy, 0).xyz;
    r10.xyz = r9.xyz * r9.xyz;
    r7.y = cmp(0 < r7.y);
    r8.zw = cmp(float2(0,0) < r5.wz);
    r5.z = (int)r7.y | (int)r8.z;
    r6.x = cmp(0 < r6.x);
    r4.z = r6.x ? 0 : r4.y;
    r4.xw = float2(0,1);
    r4.xy = r5.zz ? r4.yx : r4.wz;
    r4.z = cmp((int)r5.x == 1);
    r4.w = (int)r7.y | (int)r4.z;
    if (r4.w != 0) {
      r11.xyz = g_SamplerGBuffer4_T.SampleLevel(g_SamplerGBuffer4_S_s, r0.xy, 0).xyz;
      r11.xyz = r11.xyz * float3(2,2,2) + float3(-1,-1,-1);
      r4.w = dot(r11.xyz, r11.xyz);
      r4.w = rsqrt(r4.w);
      r11.xyz = r11.xyz * r4.www;
      r10.xyz = r10.xyz * r6.yyy;
    } else {
      r11.xyz = float3(0,0,0);
      r4.z = 0;
    }
    r4.w = r8.w ? 1.000000 : 0;
    r9.xyz = r9.xyz * r9.xyz + float3(-0.0399999991,-0.0399999991,-0.0399999991);
    r9.xyz = r4.yyy * r9.xyz + float3(0.0399999991,0.0399999991,0.0399999991);
  } else {
    r11.xyz = float3(0,0,0);
    r10.xyz = float3(1,1,1);
    r9.xyz = float3(1,1,1);
    r0.w = 1;
    r4.xzw = float3(1,0,0);
  }
  r5.xz = g_LightParam.m_Attenuation.xy * r2.zz + g_LightParam.m_Attenuation.zz;
  r6.xy = r5.xz * r5.xz;
  r5.xz = r6.xy * r5.xz;
  r5.xz = max(g_LightParam.m_Attenuation.ww, r5.xz);
  r5.xz = min(float2(1,1), r5.xz);
  r2.w = 1;
  r4.y = dot(r2.xyzw, g_UnderWaterParam.m_ViewSpaceHeightAttenuationPlane.xyzw);
  r4.y = saturate(g_UnderWaterParam.m_Param.y * r4.y);
  r4.y = 1 + -r4.y;
  r6.x = dot(g_CameraParameter.m_InverseViewMatrix._m00_m01_m02_m03, r2.xyzw);
  r6.y = dot(g_CameraParameter.m_InverseViewMatrix._m20_m21_m22_m23, r2.xyzw);
  r12.xyzw = g_UnderWaterParam.m_UvScroll.xxyy * float4(1,1,-1,1) + r6.xyxy;
  r12.xyzw = g_UnderWaterParam.m_UvSize.xxyy * r12.xyzw;
  r6.x = g_SamplerCaustics_T.Sample(g_SamplerCaustics_S_s, r12.xy).x;
  r6.y = g_SamplerCaustics_T.Sample(g_SamplerCaustics_S_s, r12.zw).x;
  r6.x = r6.x + r6.y;
  r6.y = r6.x * r6.x;
  r6.y = r6.y * r6.y;
  r6.x = r6.x * r6.y;
  r6.x = g_UnderWaterParam.m_UvSize.z * r6.x;
  r6.x = r6.x * r4.y;
  r6.y = dot(r2.xyzw, g_UnderWaterParam.m_ViewSpaceWaterPlane.xyzw);
  r6.y = -0.5 + r6.y;
  r6.y = cmp(r6.y >= 0);
  r6.y = r6.y ? 1.000000 : 0;
  r6.x = r6.x * r6.y;
  r6.y = dot(r1.xyz, -g_UnderWaterParam.m_ViewSpaceWaterPlane.xyz);
  r6.y = -0.300000012 + r6.y;
  r6.y = max(0, r6.y);
  r6.x = r6.y * r6.x;
  r6.x = 1.42857146 * r6.x;
  r6.y = -g_UnderWaterParam.m_Param.z + -r2.z;
  r6.y = saturate(-r6.y * g_UnderWaterParam.m_Param.w + 1);
  r6.x = r6.x * r6.y + 1;
  r4.y = r6.x * r4.y;
  r5.xz = r5.xz * r4.yy;
  r4.y = cmp(0 < g_LightParam.m_LightFadeValueStatic);
  r6.x = dot(g_CloudShadowMatrix._m00_m01_m02_m03, r2.xyzw);
  r6.y = dot(g_CloudShadowMatrix._m10_m11_m12_m13, r2.xyzw);
  r2.w = dot(g_CloudShadowMatrix._m30_m31_m32_m33, r2.xyzw);
  r6.xy = r6.xy / r2.ww;
  r2.w = dot(r6.xy, r6.xy);
  r6.xy = r6.xy * float2(0.5,-0.5) + float2(0.5,-0.5);
  r12.xyzw = g_CloudShadowSampler_T.Sample(g_CloudShadowSampler_S_s, r6.xy).xyzw;
  r2.w = 10 * r2.w;
  r2.w = min(1, r2.w);
  r6.xy = r12.zw + -r12.xy;
  r6.xy = r2.ww * r6.xy + r12.xy;
  r6.xy = r4.yy ? r6.xy : float2(1,1);
  r0.x = g_SamplerShadowMask_T.Sample(g_SamplerShadowMask_S_s, r0.xy).x;
  r0.y = g_DirectionalShadowParameter.m_ShadowDistance.z + r2.z;
  r0.y = saturate(g_DirectionalShadowParameter.m_ShadowMapParameter.z * r0.y);
  r0.y = 1 + -r0.y;
  r0.y = r0.y * r0.y;
  r2.w = g_DirectionalShadowParameter.m_ShadowMapParameter.w + -r0.x;
  r0.y = r0.y * r2.w + r0.x;
  r0.x = min(r0.y, r0.x);
  r0.xy = r0.xx * r6.xy;
  r2.w = r0.x + r0.y;
  r2.w = cmp(0 < r2.w);
  r2.w = (int)r8.x | (int)r2.w;
  // mod (debug): the game's skin transmission (backlit ears, fingers) is multiplied by the sun
  // shadow, and the side facing away from the sun is always in the head's own shadow. Test: run the
  // block for shadowed pixels with a transmission thickness (diffuse and specular stay 0 there, they
  // are multiplied by the shadow) and leave the shadow out of the transmission.
  const bool transmission_forced = CUSTOM_TRANSMISSION_TEST != 0.f && r2.w == 0 && r4.x < 1 && r5.w > 0;
  if (transmission_forced) r2.w = 1;
  if (r2.w != 0) {
    if (r0.x + r0.y > 0.f) r0.xy *= ScreenSpaceShadow(v0.xy, r2.xyz, r1.xyz, g_LightParam.m_Direction.xyz);  // mod: contact shadows
    r12.xy = r0.xy * r0.xy;
    r12.z = saturate(dot(r1.xyz, g_LightParam.m_Direction.xyz));
    brdf_factor = DiffuseBrdfFactor(r1.xyz, r2.xyz, g_LightParam.m_Direction.xyz, brdf_roughness, brdf_albedo, r12.z);  // mod
    brdf_set = true;
    r13.xyz = -r2.xyz * r0.zzz + -g_LightParam.m_Direction.xyz;
    r13.xyz = r13.xyz * float3(0.5,0.5,0.5) + g_LightParam.m_Direction.xyz;
    r0.x = dot(r13.xyz, r13.xyz);
    r0.x = rsqrt(r0.x);
    r13.xyz = r13.xyz * r0.xxx;
    r0.y = saturate(dot(r1.xyz, r13.xyz));
    r0.x = max(0.0399999991, r12.y);
    r13.xyz = r8.xxx ? r13.xyz : g_LightParam.m_Direction.xyz;
    r0.xy = r8.xx ? r0.xy : r12.yz;
    r6.xy = cmp(float2(0,0) < r0.xy);
    r2.w = r1.w ? r6.x : 0;
    r2.w = r6.y ? r2.w : 0;
    if (r2.w != 0) {
      if (r8.y != 0) {
        r2.w = 1 + -r0.y;
        r4.y = dot(-r3.xyz, r1.xyz);
        r4.y = r4.y + r4.y;
        r8.xzw = r1.xyz * -r4.yyy + -r3.xyz;
        r4.y = saturate(dot(r8.xzw, r13.xyz));
        r4.y = log2(r4.y);
        r4.y = r4.y * r3.w;
        r4.y = exp2(r4.y);
        r2.w = r2.w * r2.w;
        r2.w = r2.w * -3 + 3;
        r2.w = min(1, r2.w);
        r8.xzw = r4.yyy * r2.www;
      } else {
        if (r4.z != 0) {
          r2.w = 1 + -r4.x;
          r4.y = r2.w * r5.w;
          r6.x = saturate(dot(r11.xyz, r3.xyz));
          r6.y = dot(r3.xyz, r13.xyz);
          r7.y = dot(r11.xyz, r13.xyz);
          r9.w = r6.x * -0.156582996 + 1.57079637;
          r10.w = 1 + -r6.x;
          r10.w = sqrt(r10.w);
          r9.w = -r9.w * r10.w + 1.57079637;
          r10.w = abs(r7.y) * -0.156582996 + 1.57079637;
          r11.w = 1 + -abs(r7.y);
          r11.w = sqrt(r11.w);
          r12.y = r11.w * r10.w;
          r12.w = cmp(r7.y >= 0);
          r10.w = -r10.w * r11.w + 3.14159274;
          r10.w = r12.w ? r12.y : r10.w;
          r10.w = 1.57079637 + -r10.w;
          r9.w = -r10.w + r9.w;
          r9.w = 0.5 * abs(r9.w);
          r9.w = cos(r9.w);
          r14.xyz = -r7.yyy * r11.xyz + r13.xyz;
          r11.xyz = -r6.xxx * r11.xyz + r3.xyz;
          r10.w = dot(r14.xyz, r11.xyz);
          r11.w = dot(r14.xyz, r14.xyz);
          r11.x = dot(r11.xyz, r11.xyz);
          r11.x = r11.w * r11.x + 9.99999975e-005;
          r11.x = rsqrt(r11.x);
          r10.w = r11.x * r10.w;
          r11.xyz = r10.www * float3(0.5,-3.6500001,17) + float3(0.5,-3.98000002,-16.7800007);
          r11.x = saturate(r11.x);
          r11.x = sqrt(r11.x);
          r12.yw = float2(1.19000006,0.800000012) / r9.ww;
          r11.w = r9.w * 0.360000014 + r12.y;
          r12.y = r0.w * r0.w;
          r13.w = 1 + -r0.w;
          r7.zw = r7.zw * r13.ww + r0.ww;
          r7.zw = r7.zw * r7.zw;
          sincos(r6.z, r14.x, r15.x);
          r6.z = r14.x + r14.x;
          r13.w = r15.x * r11.x;
          r14.y = -r6.x * r6.x + 1;
          r14.y = sqrt(r14.y);
          r14.x = r14.x * r6.x;
          r13.w = r13.w * r14.y + r14.x;
          r12.y = r12.y * r11.x;
          r14.xy = float2(1.41421354,3.54490781) * r12.yy;
          r6.x = r7.y + r6.x;
          r6.z = -r6.z * r13.w + r6.x;
          r6.z = r6.z * r6.z;
          r6.z = -0.5 * r6.z;
          r7.y = r14.x * r14.x;
          r6.z = r6.z / r7.y;
          r6.z = 1.44269502 * r6.z;
          r6.z = exp2(r6.z);
          r6.z = r6.z / r14.y;
          r6.z = r6.z * r11.x;
          r7.y = saturate(r6.y * 0.5 + 0.5);
          r7.y = sqrt(r7.y);
          r7.y = 1 + -r7.y;
          r12.y = r7.y * r7.y;
          r12.y = r12.y * r12.y;
          r7.y = r12.y * r7.y;
          r7.y = r7.y * 0.953479409 + 0.0465205684;
          r6.z = r7.y * r6.z;
          r6.y = saturate(-r6.y);
          r2.w = r2.w * r5.w + -1;
          r2.w = r6.y * r2.w + 1;
          r6.y = r6.x + -r6.w;
          r6.y = r6.y * r6.y;
          r6.yz = float2(-0.5,0.25) * r6.yz;
          r14.xy = r7.zw * r7.zw;
          r6.y = r6.y / r14.x;
          r6.y = 1.44269502 * r6.y;
          r6.y = exp2(r6.y);
          r7.yz = float2(2.50662827,2.50662827) * r7.zw;
          r6.y = r6.y / r7.y;
          r6.w = 1 / r11.w;
          r7.y = -r10.w * 0.800000012 + 0.600000024;
          r7.y = r6.w * r7.y + 1;
          r7.y = r11.x * r7.y;
          r7.w = -r7.y * r7.y + 1;
          r7.w = max(0, r7.w);
          r7.w = sqrt(r7.w);
          r7.w = -r9.w * r7.w + 1;
          r10.w = r7.w * r7.w;
          r10.w = r10.w * r10.w;
          r7.w = r10.w * r7.w;
          r7.w = min(1, r7.w);
          r7.w = r7.w * 0.953479409 + 0.0465205684;
          r7.w = 1 + -r7.w;
          r7.w = r7.w * r7.w;
          r6.w = r7.y * r6.w;
          r6.w = -r6.w * r6.w + 1;
          r6.w = sqrt(r6.w);
          r6.w = 0.5 * r6.w;
          r6.w = r6.w / r9.w;
          r10.xyz = log2(abs(r10.xyz));
          r14.xzw = r10.xyz * r6.www;
          r14.xzw = exp2(r14.xzw);
          r14.xzw = min(float3(1,1,1), r14.xzw);
          r11.xy = float2(1.44269502,1.44269502) * r11.yz;
          r11.xy = exp2(r11.xy);
          r6.y = r11.x * r6.y;
          r6.y = r6.y * r7.w;
          r11.xzw = r6.yyy * r14.xzw;
          r11.xzw = r11.xzw * r4.yyy;
          r6.yzw = r6.zzz * r2.www + r11.xzw;
          r2.w = r6.x + -r7.x;
          r2.w = r2.w * r2.w;
          r2.w = -0.5 * r2.w;
          r2.w = r2.w / r14.y;
          r2.w = 1.44269502 * r2.w;
          r2.w = exp2(r2.w);
          r2.w = r2.w / r7.z;
          r4.y = -r9.w * 0.5 + 1;
          r6.x = r4.y * r4.y;
          r6.x = r6.x * r6.x;
          r4.y = r6.x * r4.y;
          r4.y = min(1, r4.y);
          r4.y = r4.y * 0.953479409 + 0.0465205684;
          r6.x = 1 + -r4.y;
          r6.x = r6.x * r6.x;
          r4.y = r6.x * r4.y;
          r7.xyz = r12.www * r10.xyz;
          r7.xyz = exp2(r7.xyz);
          r7.xyz = min(float3(1,1,1), r7.xyz);
          r2.w = r2.w * r11.y;
          r2.w = r2.w * r4.y;
          r6.xyz = r2.www * r7.xyz + r6.yzw;
          r8.xzw = min(float3(0,0,0), -r6.xyz);
          r8.xzw = -r8.xzw;
        } else {
          r2.w = cmp(0 < r4.w);
          if (r2.w != 0) {
            r2.w = saturate(dot(r1.xyz, r13.xyz));
            r4.y = dot(r1.xyz, r3.xyz);
            r6.xyz = -r2.xyz * r0.zzz + r13.xyz;
            r6.w = dot(r6.xyz, r6.xyz);
            r6.w = rsqrt(r6.w);
            r6.xyz = r6.xyz * r6.www;
            r6.w = saturate(dot(r3.xyz, r6.xyz));
            r7.xyz = float3(1,1,1) + -r9.xyz;
            r6.w = 1 + -r6.w;
            r7.w = r6.w * r6.w;
            r7.w = r7.w * r7.w;
            r6.w = r7.w * r6.w;
            r7.xyz = r7.xyz * r6.www + r9.xyz;
            r6.x = saturate(dot(r1.xyz, r6.xyz));
            r6.y = r0.w * r0.w;
            r6.y = max(0.00100000005, r6.y);
            r6.z = r6.y * r6.y;
            r6.w = max(0.00100000005, r6.z);
            r6.x = r6.x * r6.x;
            r7.w = r6.y * r6.y + -1;
            r7.w = r6.x * r7.w + 1;
            r7.w = r7.w * r7.w;
            r7.w = 3.14159274 * r7.w;
            r7.w = rcp(r7.w);
            r6.z = r7.w * r6.z;
            r7.w = r6.w * r6.w;
            r6.w = r6.w * r6.w + -1;
            r6.x = r6.x * r6.w + 1;
            r6.x = r6.x * r6.x;
            r6.x = 3.14159274 * r6.x;
            r6.x = rcp(r6.x);
            r6.x = r7.w * r6.x;
            r6.w = 1 + r0.w;
            r6.w = r6.w * r6.w;
            r7.w = 0.125 * r6.w;
            r6.w = -r6.w * 0.125 + 1;
            r9.w = r2.w * r6.w + r7.w;
            r9.w = rcp(r9.w);
            r9.w = r9.w * r2.w;
            r6.w = abs(r4.y) * r6.w + r7.w;
            r6.w = rcp(r6.w);
            r6.w = r6.w * abs(r4.y);
            r6.w = r9.w * r6.w;
            r6.y = 1 + r6.y;
            r6.y = r6.y * r6.y;
            r7.w = 0.125 * r6.y;
            r6.y = -r6.y * 0.125 + 1;
            r9.w = r2.w * r6.y + r7.w;
            r9.w = rcp(r9.w);
            r9.w = r9.w * r2.w;
            r6.y = abs(r4.y) * r6.y + r7.w;
            r6.y = rcp(r6.y);
            r6.y = r6.y * abs(r4.y);
            r6.y = r9.w * r6.y;
            r4.w = r4.w * -0.150000006 + 1;
            r6.x = r6.x * r6.y;
            r6.y = r6.z * r6.w + -r6.x;
            r4.w = r4.w * r6.y + r6.x;
            r6.xyz = r7.xyz * r4.www;
            r2.w = abs(r4.y) * r2.w;
            r2.w = r2.w * 4 + 9.99999994e-009;
            r2.w = rcp(r2.w);
            r8.xzw = r6.xyz * r2.www;
          } else {
            r2.w = saturate(dot(r1.xyz, r13.xyz));
            r4.y = dot(r1.xyz, r3.xyz);
            r6.xyz = -r2.xyz * r0.zzz + r13.xyz;
            r4.w = dot(r6.xyz, r6.xyz);
            r4.w = rsqrt(r4.w);
            r6.xyz = r6.xyz * r4.www;
            r4.w = saturate(dot(r3.xyz, r6.xyz));
            r7.xyz = float3(1,1,1) + -r9.xyz;
            r4.w = 1 + -r4.w;
            r6.w = r4.w * r4.w;
            r6.w = r6.w * r6.w;
            r4.w = r6.w * r4.w;
            r7.xyz = r7.xyz * r4.www + r9.xyz;
            r4.w = abs(r4.y) * r2.w;
            r6.x = saturate(dot(r1.xyz, r6.xyz));
            r6.y = r0.w * r0.w;
            r6.y = max(0.00100000005, r6.y);
            r6.z = r6.y * r6.y;
            r6.x = r6.x * r6.x;
            r6.y = r6.y * r6.y + -1;
            r6.x = r6.x * r6.y + 1;
            r6.x = r6.x * r6.x;
            r6.x = 3.14159274 * r6.x;
            r6.x = rcp(r6.x);
            r6.y = 1 + r0.w;
            r6.xy = r6.zy * r6.xy;
            r6.z = 0.125 * r6.y;
            r6.y = -r6.y * 0.125 + 1;
            r6.w = r2.w * r6.y + r6.z;
            r6.w = rcp(r6.w);
            r2.w = r6.w * r2.w;
            r6.y = abs(r4.y) * r6.y + r6.z;
            r6.y = rcp(r6.y);
            r4.y = r6.y * abs(r4.y);
            r2.w = r4.y * r2.w;
            r6.xyz = r7.xyz * r6.xxx;
            r6.xyz = r6.xyz * r2.www;
            r2.w = 4 * r4.w;
            r2.w = rcp(r2.w);
            r6.xyz = r6.xyz * r2.www;
            r2.w = cmp(0 >= r4.w);
            r8.xzw = r2.www ? float3(0,0,0) : r6.xyz;
          }
        }
      }
      r2.w = 3.14159274 * r0.y;
      r4.y = r8.y ? 1.000000 : 0;
      r0.y = -r0.y * 3.14159274 + 1;
      r0.y = r4.y * r0.y + r2.w;
      r0.x = r0.y * r0.x;
      r6.xyz = r8.xzw * r0.xxx;
      r6.xyz = min(float3(100,100,100), r6.xyz);
    } else {
      r6.xyz = float3(0,0,0);
    }
    r7.xyz = (brdf_set ? brdf_factor : r12.zzz) * r12.xxx;  // mod: diffuse BRDF
    r0.x = cmp(r4.x < 1);
    if (r0.x != 0) {
      r0.x = 4 * r4.x;
      r0.x = -r0.x * r0.x;
      r0.y = (uint)r5.y;
      r10.x = 0.015625 * r0.y;
      r10.yzw = float3(0.875,0.90625,0.9375);
      r4.xyw = g_SamplerSubsurfaceKernel_T.SampleLevel(g_SamplerSubsurfaceKernel_S_s, r10.yx, 0).xyz;
      r8.xzw = float3(40.0748634,10.304965,1.58537912) * r0.xxx;
      r8.xzw = exp2(r8.xzw);
      r11.xyz = g_SamplerSubsurfaceKernel_T.SampleLevel(g_SamplerSubsurfaceKernel_S_s, r10.zx, 0).xyz;
      r11.xyz = r11.xyz * r8.zzz;
      r4.xyw = r4.xyw * r8.xxx + r11.xyz;
      r10.xyz = g_SamplerSubsurfaceKernel_T.SampleLevel(g_SamplerSubsurfaceKernel_S_s, r10.wx, 0).xyz;
      r4.xyw = r10.xyz * r8.www + r4.xyw;
      r0.x = dot(r13.xyz, -r1.xyz);
      r0.x = saturate(0.300000012 + r0.x);
      r4.xyw = r4.xyw * r0.xxx;
      r4.xyw = r4.xyw * (CUSTOM_TRANSMISSION_TEST != 0.f ? 1.f : r12.x);  // mod (debug): see transmission_forced
      r7.xyz = r4.xyw * r5.www + r7.zzz;
    }
    r4.xyw = g_LightParam.m_DiffuseColor.xyz * r7.xyz;
    r7.xyz = g_LightParam.m_SpecularColor.xyz * r6.xyz;
    r0.x = r6.x + r6.y;
    r0.x = r0.x + r6.z;
    r6.w = 0.333333343 * r0.x;
    r10.w = 1;
  } else {
    r4.xyw = float3(0,0,0);
    r10.w = 0;
    r7.xyz = float3(0,0,0);
    r6.w = 0;
  }
  if (r1.w != 0) {
#if defined(SUN_FAKE_SPECULAR_COUNT) && SUN_FAKE_SPECULAR_COUNT >= 2
    // 0x71EEC21F (2) / 0x6A2EEAD2 (3 fake specular lights), see sun_fake_specular.hlsli.
    r0.xyz = SunFakeSpecular(r1.xyz, r3.xyz, r3.w, r8.y != 0, r9.xyz, r0.w, r4.z == 0);
#else
    r0.x = saturate(dot(r1.xyz, g_FakeSpecularParam[0].m_Direction.xyz));
    r0.y = cmp(0 < r0.x);
    r1.w = ~(int)r4.z;
    r0.y = r0.y ? r1.w : 0;
    if (r0.y != 0) {
      if (r8.y != 0) {
        r0.y = 1 + -r0.x;
        r1.w = dot(-r3.xyz, r1.xyz);
        r1.w = r1.w + r1.w;
        r8.xzw = r1.xyz * -r1.www + -r3.xyz;
        r1.w = saturate(dot(r8.xzw, g_FakeSpecularParam[0].m_Direction.xyz));
        r1.w = log2(r1.w);
        r1.w = r3.w * r1.w;
        r1.w = exp2(r1.w);
        r0.y = r0.y * r0.y;
        r0.y = r0.y * -3 + 3;
        r0.y = min(1, r0.y);
        r8.xzw = r1.www * r0.yyy;
      } else {
        r0.y = dot(r1.xyz, r3.xyz);
        r2.xyz = -r2.xyz * r0.zzz + g_FakeSpecularParam[0].m_Direction.xyz;
        r0.z = dot(r2.xyz, r2.xyz);
        r0.z = rsqrt(r0.z);
        r2.xyz = r2.xyz * r0.zzz;
        r0.z = saturate(dot(r3.xyz, r2.xyz));
        r3.xyz = float3(1,1,1) + -r9.xyz;
        r0.z = 1 + -r0.z;
        r1.w = r0.z * r0.z;
        r1.w = r1.w * r1.w;
        r0.z = r1.w * r0.z;
        r3.xyz = r3.xyz * r0.zzz + r9.xyz;
        r0.z = r0.x * abs(r0.y);
        r1.x = saturate(dot(r1.xyz, r2.xyz));
        r1.y = r0.w * r0.w;
        r1.y = max(0.00100000005, r1.y);
        r1.z = r1.y * r1.y;
        r1.x = r1.x * r1.x;
        r1.y = r1.y * r1.y + -1;
        r1.x = r1.x * r1.y + 1;
        r1.x = r1.x * r1.x;
        r1.x = 3.14159274 * r1.x;
        r1.x = rcp(r1.x);
        r1.x = r1.z * r1.x;
        r0.w = 1 + r0.w;
        r0.w = r0.w * r0.w;
        r1.y = 0.125 * r0.w;
        r0.w = -r0.w * 0.125 + 1;
        r1.z = r0.x * r0.w + r1.y;
        r1.z = rcp(r1.z);
        r1.z = r1.z * r0.x;
        r0.w = abs(r0.y) * r0.w + r1.y;
        r0.w = rcp(r0.w);
        r0.y = abs(r0.y) * r0.w;
        r0.y = r1.z * r0.y;
        r1.xyz = r3.xyz * r1.xxx;
        r1.xyz = r1.xyz * r0.yyy;
        r0.y = 4 * r0.z;
        r0.y = rcp(r0.y);
        r1.xyz = r1.xyz * r0.yyy;
        r0.y = cmp(0 >= r0.z);
        r8.xzw = r0.yyy ? float3(0,0,0) : r1.xyz;
      }
      r0.y = 3.14159274 * r0.x;
      r0.z = r8.y ? 1.000000 : 0;
      r0.x = -r0.x * 3.14159274 + 1;
      r0.x = r0.z * r0.x + r0.y;
      r0.xyz = r8.xzw * r0.xxx;
      r0.xyz = min(float3(100,100,100), r0.xyz);
    } else {
      r0.xyz = float3(0,0,0);
    }
    r0.xyz = g_FakeSpecularParam[0].m_Color.xyz * r0.xyz;
#endif
  } else {
    r0.xyz = float3(0,0,0);
  }
  r0.xyz = r7.xyz + r0.xyz;
  r10.xyz = r4.xyw * r5.xxx;
  r6.xyz = r0.xyz * r5.zzz;
  o0.xyzw = r10.xyzw;
  o1.xyzw = r6.xyzw;
  return;
}