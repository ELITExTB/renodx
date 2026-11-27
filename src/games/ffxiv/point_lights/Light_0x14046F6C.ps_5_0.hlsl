// Light pre-pass light (point/spot), generated from the 3Dmigoto decompile.
// Only used when a diffuse BRDF other than Lambert is selected (otherwise the original shader runs):
// the diffuse output is scaled by BRDF / Lambert, see point_light_common.hlsli.
#include "../point_light_common.hlsli"
// ---- Created with 3Dmigoto v1.3.16 on Fri Nov 27 15:03:12 2026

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
SamplerState g_SamplerGBuffer3_S_s : register(s4);
SamplerState g_SamplerGBuffer4_S_s : register(s5);
SamplerState g_SamplerAttenuation_S_s : register(s6);
SamplerState g_SamplerOmniShadowIndexTable_S_s : register(s8);
SamplerComparisonState g_SamplerOmniShadowStatic_S_s : register(s7);
Texture2D<float4> g_SamplerDepth_T : register(t0);
Texture2D<float4> g_SamplerOcclusion_T : register(t1);
StructuredBuffer<ShaderTypeParameter> g_ShaderTypeParameter : register(t2);
Texture2D<float4> g_SamplerGBuffer_T : register(t3);
Texture2D<float4> g_SamplerGBuffer1_T : register(t4);
Texture2D<float4> g_SamplerGBuffer3_T : register(t5);
Texture2D<float4> g_SamplerGBuffer4_T : register(t6);
Texture2D<float4> g_SamplerAttenuation_T : register(t7);
Texture2D<float4> g_SamplerOmniShadowStatic_T : register(t8);
TextureCube<float4> g_SamplerOmniShadowIndexTable_T : register(t9);


// 3Dmigoto declarations
#define cmp -


void LightMain(
  float4 v0 : SV_POSITION0,
  out float4 o0 : SV_TARGET0,
  out float4 o1 : SV_TARGET1) {
  float4 r0,r1,r2,r3,r4,r5,r6,r7;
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
  r2.x = dot(g_LightParam.m_LightMapMatrix._m00_m01_m02_m03, r1.xyzw);
  r2.y = dot(g_LightParam.m_LightMapMatrix._m10_m11_m12_m13, r1.xyzw);
  r2.z = dot(g_LightParam.m_LightMapMatrix._m20_m21_m22_m23, r1.xyzw);
  r3.xyz = -g_LightParam.m_Position.xyz + r1.xyz;
  r0.z = dot(g_LightParam.m_Direction.xyz, r3.xyz);
  r0.z = saturate(g_LightParam.m_Attenuation.x * r0.z);
  r3.xyz = g_LightParam.m_Direction.xyz * r0.zzz + g_LightParam.m_Position.xyz;
  r3.xyz = r3.xyz + -r1.xyz;
  r0.z = dot(r3.xyz, r3.xyz);
  r0.w = rsqrt(r0.z);
  r3.xyz = r3.xyz * r0.www;
  r1.w = cmp(0 >= g_LightDrawParam.SemiTransparency);
  if (r1.w != 0) {
    r4.xyzw = g_SamplerGBuffer_T.SampleLevel(g_SamplerGBuffer_S_s, r0.xy, 0).xyzw;
    r1.w = g_SamplerGBuffer1_T.SampleLevel(g_SamplerGBuffer1_S_s, r0.xy, 0).x;
    r5.xyzw = g_SamplerGBuffer4_T.SampleLevel(g_SamplerGBuffer4_S_s, r0.xy, 0).xyzw;
    r2.w = r4.w * 255 + 0.5;
    r2.w = (uint)r2.w;
    r3.w = g_ShaderTypeParameter[r2.w].LightingType;
    r4.w = g_ShaderTypeParameter[r2.w].FurLength;
    r2.w = (uint)r2.w >> 5;
    r2.w = cmp((int)r2.w == 1);
    r3.w = cmp((int)r3.w == 1);
    r4.w = cmp(0 < r4.w);
    r3.w = (int)r3.w | (int)r4.w;
    r4.xyz = float3(-0.5,-0.5,-0.5) + r4.xyz;
    r6.xyz = float3(-0.5,-0.5,-0.5) + r5.xyz;
    r4.w = 0.5 * g_ShadowBiasParameter.m_CharaShadowBias;
    r6.w = g_ShadowBiasParameter.m_CharaShadowBias;
    r7.xyzw = r3.wwww ? r4.xyzw : r6.xyzw;
    r3.w = cmp(0 < r5.w);
    r1.w = cmp(r1.w >= 1);
    r1.w = (int)r1.w | (int)r3.w;
    r4.w = 0.5 * g_ShadowBiasParameter.m_BGShadowBias;
    r6.w = g_ShadowBiasParameter.m_BGShadowBias;
    r4.xyzw = r1.wwww ? r4.xyzw : r6.xyzw;
    r4.xyzw = r2.wwww ? r7.wxyz : r4.wxyz;
    r5.x = dot(g_CameraParameter.m_ViewMatrix._m00_m01_m02, r4.yzw);
    r5.y = dot(g_CameraParameter.m_ViewMatrix._m10_m11_m12, r4.yzw);
    r5.z = dot(g_CameraParameter.m_ViewMatrix._m20_m21_m22, r4.yzw);
    r1.w = dot(r5.xyz, r5.xyz);
    r1.w = rsqrt(r1.w);
    r4.yzw = r5.xyz * r1.www;
  } else {
    r4.xyzw = float4(0,0,0,0);
  }
  r1.w = dot(r4.yzw, r3.xyz);
  r1.w = saturate(abs(r1.w) / g_ShadowBiasParameter.m_AngleThreshold);
  r1.w = 1 + -r1.w;
  r1.w = r4.x * r1.w;
  r1.xyz = r1.www * r4.yzw + r1.xyz;
  r2.xyz = g_SamplerOmniShadowIndexTable_T.Sample(g_SamplerOmniShadowIndexTable_S_s, r2.xyz).yzw;
  r2.x = dot(r2.xyz, float3(1,2,3));
  r2.x = 0.100000001 + r2.x;
  r2.x = (int)r2.x;
  r2.y = (uint)r2.x << 2;
  r1.w = 1;
  r4.x = dot(g_OmniShadowParam[0].m_ViewProjectionMatrix[(uint)(r2.y)/4]._m00_m01_m02_m03, r1.xyzw);
  r4.y = dot(g_OmniShadowParam[0].m_ViewProjectionMatrix[(uint)(r2.y)/4]._m10_m11_m12_m13, r1.xyzw);
  r4.z = dot(g_OmniShadowParam[0].m_ViewProjectionMatrix[(uint)(r2.y)/4]._m20_m21_m22_m23, r1.xyzw);
  r1.x = dot(g_OmniShadowParam[0].m_ViewProjectionMatrix[(uint)(r2.y)/4]._m30_m31_m32_m33, r1.xyzw);
  r1.xyz = r4.zxy / r1.xxx;
  r1.yz = max(g_OmniShadowParam[0].m_ShadowTexCoordMinMax[(uint)(r2.x)].xy, r1.yz);
  r1.yz = min(g_OmniShadowParam[0].m_ShadowTexCoordMinMax[(uint)(r2.x)].zw, r1.yz);
  r1.x = saturate(r1.x);
  r1.x = g_SamplerOmniShadowStatic_T.SampleCmpLevelZero(g_SamplerOmniShadowStatic_S_s, r1.yz, r1.x).x;
  r1.y = 1 + -r1.x;
  r1.x = saturate(g_LightParam.m_LightFadeValueStatic * r1.y + r1.x);
  r2.xyzw = g_SamplerGBuffer_T.SampleLevel(g_SamplerGBuffer_S_s, r0.xy, 0).xyzw;
  r1.y = r2.w * 255 + 0.5;
  r1.y = (uint)r1.y;
  r1.y = (uint)r1.y >> 5;
  r1.y = cmp((int)r1.y == 1);
  r1.z = g_SamplerGBuffer3_T.SampleLevel(g_SamplerGBuffer3_S_s, r0.xy, 0).w;
  r1.y = r1.y ? 0 : 1;
  r1.y = r1.z * r1.y;
  r0.x = g_SamplerOcclusion_T.Sample(g_SamplerOcclusion_S_s, r0.xy).x;
  r0.y = min(1, r1.y);
  r0.x = -1 + r0.x;
  r0.x = r0.y * r0.x + 1;
  r0.x = min(r1.x, r0.x);
  r0.y = -0.00100000005 + r0.x;
  r0.y = cmp(r0.y < 0);
  if (r0.y != 0) discard;
  r1.x = g_LightParam.m_Attenuation.z * r0.z;
  r0.y = -r0.z * g_LightParam.m_Attenuation.z + 1;
  r0.y = cmp(r0.y < 0);
  if (r0.y != 0) discard;
  r0.y = g_LightParam.m_Attenuation.w * r0.w;
  r0.y = r0.y / r0.z;
  r1.y = 0;
  r0.z = g_SamplerAttenuation_T.Sample(g_SamplerAttenuation_S_s, r1.xy).x;
  r0.y = saturate(r0.y * r0.z);
  r0.x = r0.x * r0.y;
  r0.yzw = float3(-0.5,-0.5,-0.5) + r2.xyz;
  r1.x = dot(g_CameraParameter.m_ViewMatrix._m00_m01_m02, r0.yzw);
  r1.y = dot(g_CameraParameter.m_ViewMatrix._m10_m11_m12, r0.yzw);
  r1.z = dot(g_CameraParameter.m_ViewMatrix._m20_m21_m22, r0.yzw);
  r0.y = dot(r1.xyz, r1.xyz);
  r0.y = rsqrt(r0.y);
  r0.yzw = r1.xyz * r0.yyy;
  r0.y = saturate(dot(r0.yzw, r3.xyz));
  r0.x = r0.y * r0.x;
  o0.xyz = g_LightParam.m_DiffuseColor.xyz * r0.xxx;
  o0.w = 1;
  o1.xyzw = float4(0,0,0,0);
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
