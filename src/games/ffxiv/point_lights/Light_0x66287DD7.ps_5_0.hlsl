// Light pre-pass light (point/spot), generated from the 3Dmigoto decompile.
// Only used when a diffuse BRDF other than Lambert is selected (otherwise the original shader runs):
// the diffuse output is scaled by BRDF / Lambert, see point_light_common.hlsli.
#include "../point_light_common.hlsli"
// ---- Created with 3Dmigoto v1.3.16 on Fri Nov 27 15:06:35 2026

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
SamplerState g_SamplerOmniShadowIndexTable_S_s : register(s9);
SamplerState g_SamplerLight_S_s : register(s10);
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
TextureCube<float4> g_SamplerOmniShadowIndexTable_T : register(t10);
TextureCube<float4> g_SamplerLight_T : register(t11);


// 3Dmigoto declarations
#define cmp -


void LightMain(
  float4 v0 : SV_POSITION0,
  out float4 o0 : SV_TARGET0,
  out float4 o1 : SV_TARGET1) {
  const float4 icb[] = { { -0.717832, 0.465862, 0, 0},
                              { 0.629774, 0.357770, 0, 0},
                              { -0.204037, -0.774002, 0, 0},
                              { 0.047447, 0.183249, 0, 0},
                              { 0.469582, -0.594888, 0, 0},
                              { 0.871063, 0.424266, 0, 0},
                              { -0.899420, 0.205702, 0, 0},
                              { -0.627754, -0.703515, 0, 0},
                              { -0.438316, 0.889279, 0, 0},
                              { -0.205112, -0.843033, 0, 0},
                              { 0.306990, -0.014699, 0, 0},
                              { -0.429899, -0.070626, 0, 0},
                              { 0.940512, -0.147715, 0, 0},
                              { -0.323208, 0.625727, 0, 0},
                              { 0.553924, 0.679850, 0, 0},
                              { -0.823675, -0.528816, 0, 0},
                              { 0.428810, -0.748754, 0, 0},
                              { -0.929465, 0.296270, 0, 0},
                              { 0.165998, 0.345296, 0, 0},
                              { 0.885795, 0.176104, 0, 0},
                              { -0.704411, 0.465140, 0, 0},
                              { 0.283662, -0.402488, 0, 0},
                              { -0.479680, -0.085975, 0, 0},
                              { 0.578650, 0.708436, 0, 0},
                              { -0.088946, 0.868613, 0, 0},
                              { -0.341102, -0.615700, 0, 0},
                              { -0.997420, -0.029328, 0, 0},
                              { 0.126371, -0.914538, 0, 0},
                              { -0.836543, -0.541163, 0, 0},
                              { 0.757282, -0.583068, 0, 0},
                              { 0.972346, -0.018089, 0, 0},
                              { 0.546906, -0.055294, 0, 0},
                              { 0.326646, 0.370863, 0, 0},
                              { 0.701271, -0.581385, 0, 0},
                              { 0.752850, 0.565580, 0, 0},
                              { 0.263916, -0.388202, 0, 0},
                              { 0.326129, 0.800618, 0, 0},
                              { -0.126818, 0.942371, 0, 0},
                              { -0.338421, 0.431192, 0, 0},
                              { -0.115358, -0.069975, 0, 0},
                              { 0.088554, -0.839682, 0, 0},
                              { -0.319521, -0.826336, 0, 0},
                              { -0.677548, -0.333775, 0, 0},
                              { -0.754780, 0.235693, 0, 0},
                              { -0.682846, 0.670771, 0, 0},
                              { 0.171704, 0.929627, 0, 0},
                              { -0.225473, 0.688597, 0, 0},
                              { 0.567810, 0.603476, 0, 0},
                              { 0.351164, 0.216909, 0, 0},
                              { -0.086710, 0.192176, 0, 0},
                              { -0.678693, 0.639760, 0, 0},
                              { -0.557262, -0.031813, 0, 0},
                              { -0.850096, 0.250736, 0, 0},
                              { -0.166716, -0.205876, 0, 0},
                              { 0.464793, -0.177048, 0, 0},
                              { -0.406386, -0.529074, 0, 0},
                              { 0.111876, -0.536872, 0, 0},
                              { -0.911131, -0.269049, 0, 0},
                              { -0.246094, -0.899281, 0, 0},
                              { 0.173793, -0.972669, 0, 0},
                              { 0.839816, 0.097796, 0, 0},
                              { 0.578998, -0.755228, 0, 0},
                              { 0.807307, -0.414598, 0, 0},
                              { 0.937184, 0.194184, 0, 0},
                              { 0.738338, -0.219267, 0, 0},
                              { 0.693544, 0.651694, 0, 0},
                              { 0.459173, 0.277188, 0, 0},
                              { 0.235617, -0.067030, 0, 0},
                              { -0.217380, -0.083870, 0, 0},
                              { -0.120333, 0.546756, 0, 0},
                              { -0.021225, -0.555728, 0, 0},
                              { 0.380085, -0.488037, 0, 0},
                              { -0.420665, 0.266104, 0, 0},
                              { -0.480354, -0.389981, 0, 0},
                              { 0.747907, -0.651324, 0, 0},
                              { -0.152119, -0.942255, 0, 0},
                              { 0.292526, -0.953092, 0, 0},
                              { -0.867431, 0.014707, 0, 0},
                              { 0.318295, 0.924704, 0, 0},
                              { -0.591001, 0.704546, 0, 0},
                              { -0.129259, 0.989619, 0, 0},
                              { -0.881174, 0.426561, 0, 0},
                              { -0.574972, -0.792068, 0, 0},
                              { -0.889834, -0.388525, 0, 0},
                              { -0.679755, -0.248731, 0, 0},
                              { -0.568251, 0.120020, 0, 0},
                              { -0.947730, -0.181874, 0, 0},
                              { -0.494249, -0.389882, 0, 0},
                              { -0.811340, -0.450178, 0, 0},
                              { -0.352054, -0.210741, 0, 0},
                              { -0.623741, -0.596225, 0, 0},
                              { -0.946366, 0.021938, 0, 0},
                              { -0.689434, -0.040026, 0, 0},
                              { -0.427385, -0.023324, 0, 0},
                              { -0.660682, 0.426285, 0, 0},
                              { -0.270226, 0.288074, 0, 0},
                              { -0.929150, 0.275735, 0, 0},
                              { -0.482591, 0.330068, 0, 0},
                              { -0.207584, -0.496258, 0, 0},
                              { -0.157681, -0.261545, 0, 0},
                              { -0.354852, -0.719299, 0, 0},
                              { 0.018720, -0.456449, 0, 0},
                              { -0.100409, -0.846971, 0, 0},
                              { 0.015495, -0.681650, 0, 0},
                              { 0.055717, -0.208196, 0, 0},
                              { -0.864333, 0.499987, 0, 0},
                              { 0.102300, -0.924984, 0, 0},
                              { 0.226777, -0.648744, 0, 0},
                              { -0.294542, -0.912769, 0, 0},
                              { 0.289890, -0.388971, 0, 0},
                              { 0.265544, -0.153597, 0, 0},
                              { -0.468514, 0.566545, 0, 0},
                              { -0.684787, 0.655373, 0, 0},
                              { -0.189640, 0.099272, 0, 0},
                              { -0.214470, 0.589586, 0, 0},
                              { -0.178817, 0.902859, 0, 0},
                              { 0.117784, 0.487105, 0, 0},
                              { -0.019279, 0.295992, 0, 0},
                              { -0.489691, 0.798749, 0, 0},
                              { 0.048591, 0.696984, 0, 0},
                              { 0.159817, 0.027851, 0, 0},
                              { 0.325673, 0.333283, 0, 0},
                              { 0.373279, 0.715186, 0, 0},
                              { 0.234921, 0.877812, 0, 0},
                              { 0.457578, 0.126299, 0, 0},
                              { 0.667606, 0.529021, 0, 0},
                              { 0.680583, 0.164658, 0, 0},
                              { 0.528890, 0.374188, 0, 0},
                              { 0.498938, -0.726878, 0, 0},
                              { 0.617102, -0.244850, 0, 0},
                              { 0.497194, -0.496552, 0, 0},
                              { 0.541596, -0.057701, 0, 0},
                              { 0.793499, -0.079932, 0, 0},
                              { 0.779223, -0.435529, 0, 0},
                              { 0.944928, -0.310032, 0, 0},
                              { 0.591011, 0.760561, 0, 0},
                              { 0.817069, 0.330493, 0, 0},
                              { 0.313171, -0.918800, 0, 0},
                              { 0.721912, -0.665767, 0, 0},
                              { 0.994273, -0.062558, 0, 0} };
  float4 r0,r1,r2,r3,r4,r5,r6,r7,r8,r9,r10,r11,r12;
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
  r3.xyz = g_LightParam.m_ClipMax.xyz + -r2.xyz;
  r3.xyz = cmp(r3.xyz < float3(0,0,0));
  r0.z = (int)r3.y | (int)r3.x;
  r0.z = (int)r3.z | (int)r0.z;
  if (r0.z != 0) discard;
  r3.xyz = g_LightParam.m_Position.xyz + -r1.xyz;
  r0.z = dot(r3.xyz, r3.xyz);
  r0.w = rsqrt(r0.z);
  r4.xyz = r3.xyz * r0.www;
  r1.w = cmp(0 >= g_LightDrawParam.SemiTransparency);
  if (r1.w != 0) {
    r5.xyzw = g_SamplerGBuffer_T.SampleLevel(g_SamplerGBuffer_S_s, r0.xy, 0).xyzw;
    r1.w = g_SamplerGBuffer1_T.SampleLevel(g_SamplerGBuffer1_S_s, r0.xy, 0).x;
    r6.xyzw = g_SamplerGBuffer4_T.SampleLevel(g_SamplerGBuffer4_S_s, r0.xy, 0).xyzw;
    r2.w = r5.w * 255 + 0.5;
    r2.w = (uint)r2.w;
    r3.w = g_ShaderTypeParameter[r2.w].LightingType;
    r4.w = g_ShaderTypeParameter[r2.w].FurLength;
    r2.w = (uint)r2.w >> 5;
    r2.w = cmp((int)r2.w == 1);
    r3.w = cmp((int)r3.w == 1);
    r4.w = cmp(0 < r4.w);
    r3.w = (int)r3.w | (int)r4.w;
    r5.xyz = float3(-0.5,-0.5,-0.5) + r5.xyz;
    r7.xyz = float3(-0.5,-0.5,-0.5) + r6.xyz;
    r5.w = 0.5 * g_ShadowBiasParameter.m_CharaShadowBias;
    r7.w = g_ShadowBiasParameter.m_CharaShadowBias;
    r8.xyzw = r3.wwww ? r5.xyzw : r7.xyzw;
    r3.w = cmp(0 < r6.w);
    r1.w = cmp(r1.w >= 1);
    r1.w = (int)r1.w | (int)r3.w;
    r5.w = 0.5 * g_ShadowBiasParameter.m_BGShadowBias;
    r7.w = g_ShadowBiasParameter.m_BGShadowBias;
    r5.xyzw = r1.wwww ? r5.xyzw : r7.xyzw;
    r5.xyzw = r2.wwww ? r8.wxyz : r5.wxyz;
    r6.x = dot(g_CameraParameter.m_ViewMatrix._m00_m01_m02, r5.yzw);
    r6.y = dot(g_CameraParameter.m_ViewMatrix._m10_m11_m12, r5.yzw);
    r6.z = dot(g_CameraParameter.m_ViewMatrix._m20_m21_m22, r5.yzw);
    r1.w = dot(r6.xyz, r6.xyz);
    r1.w = rsqrt(r1.w);
    r5.yzw = r6.xyz * r1.www;
  } else {
    r5.xyzw = float4(0,0,0,0);
  }
  r1.w = dot(r5.yzw, r4.xyz);
  r1.w = saturate(abs(r1.w) / g_ShadowBiasParameter.m_AngleThreshold);
  r1.w = 1 + -r1.w;
  r1.w = r5.x * r1.w;
  r5.xyz = r1.www * r5.yzw + r1.xyz;
  r6.xyz = g_SamplerOmniShadowIndexTable_T.Sample(g_SamplerOmniShadowIndexTable_S_s, r2.xyz).yzw;
  r1.w = dot(r6.xyz, float3(1,2,3));
  r1.w = 0.100000001 + r1.w;
  r1.w = (int)r1.w;
  r2.w = (uint)r1.w << 2;
  r5.w = 1;
  r6.x = dot(g_OmniShadowParam[0].m_ViewProjectionMatrix[(uint)(r2.w)/4]._m00_m01_m02_m03, r5.xyzw);
  r6.y = dot(g_OmniShadowParam[0].m_ViewProjectionMatrix[(uint)(r2.w)/4]._m10_m11_m12_m13, r5.xyzw);
  r6.z = dot(g_OmniShadowParam[0].m_ViewProjectionMatrix[(uint)(r2.w)/4]._m20_m21_m22_m23, r5.xyzw);
  r2.w = dot(g_OmniShadowParam[0].m_ViewProjectionMatrix[(uint)(r2.w)/4]._m30_m31_m32_m33, r5.xyzw);
  r5.xyz = r6.xyz / r2.www;
  r6.xy = max(g_OmniShadowParam[0].m_ShadowTexCoordMinMax[(uint)(r1.w)].xy, r5.xy);
  r5.xy = min(g_OmniShadowParam[0].m_ShadowTexCoordMinMax[(uint)(r1.w)].zw, r6.xy);
  r5.z = saturate(r5.z);
  g_SamplerOmniShadowStatic_T.GetDimensions(0, fDest.x, fDest.y, fDest.z);
  r6.xy = fDest.xy;
  r6.xy = float2(2,2) / r6.xy;
  r1.w = dot(v0.xy, float2(12.9898005,78.2330017));
  r1.w = 439 + r1.w;
  r1.w = sin(r1.w);
  r1.w = 43758.5469 * r1.w;
  r1.w = frac(r1.w);
  r1.w = 6.28318548 * r1.w;
  sincos(r1.w, r7.x, r8.x);
  r9.z = 0;
  r1.w = 0;
  r2.w = 30;
  while (true) {
    r3.w = cmp((int)r2.w >= 45);
    if (r3.w != 0) break;
    r6.zw = icb[r2.w+0].yx * r7.xx;
    r10.x = r8.x * icb[r2.w+0].x + -r6.z;
    r10.y = r8.x * icb[r2.w+0].y + r6.w;
    r9.xy = r10.xy * r6.xy;
    r7.yzw = r9.xyz + r5.xyz;
    r3.w = g_SamplerOmniShadowStatic_T.SampleCmpLevelZero(g_SamplerOmniShadowStatic_S_s, r7.yz, r7.w).x;
    r1.w = r3.w + r1.w;
    r2.w = (int)r2.w + 1;
  }
  r2.w = 0.0666666701 * r1.w;
  r1.w = -r1.w * 0.0666666701 + 1;
  r1.w = saturate(g_LightParam.m_LightFadeValueStatic * r1.w + r2.w);
  r5.xyzw = g_SamplerGBuffer_T.SampleLevel(g_SamplerGBuffer_S_s, r0.xy, 0).xyzw;
  r2.w = r5.w * 255 + 0.5;
  r2.w = (uint)r2.w;
  r2.w = (uint)r2.w >> 5;
  r2.w = cmp((int)r2.w == 1);
  r3.w = g_SamplerGBuffer3_T.SampleLevel(g_SamplerGBuffer3_S_s, r0.xy, 0).w;
  r2.w = r2.w ? 0 : 1;
  r2.w = r3.w * r2.w;
  r3.w = g_SamplerOcclusion_T.Sample(g_SamplerOcclusion_S_s, r0.xy).x;
  r2.w = min(1, r2.w);
  r3.w = -1 + r3.w;
  r2.w = r2.w * r3.w + 1;
  r1.w = min(r2.w, r1.w);
  r2.w = -0.00100000005 + r1.w;
  r2.w = cmp(r2.w < 0);
  if (r2.w != 0) discard;
  r6.x = g_LightParam.m_Attenuation.z * r0.z;
  r2.w = -r0.z * g_LightParam.m_Attenuation.z + 1;
  r2.w = cmp(r2.w < 0);
  if (r2.w != 0) discard;
  r2.w = g_LightParam.m_Attenuation.w * r0.w;
  r0.z = r2.w / r0.z;
  r6.y = 0;
  r2.w = g_SamplerAttenuation_T.Sample(g_SamplerAttenuation_S_s, r6.xy).x;
  r0.z = saturate(r2.w * r0.z);
  r0.z = r1.w * r0.z;
  r5.xyz = float3(-0.5,-0.5,-0.5) + r5.xyz;
  r6.x = dot(g_CameraParameter.m_ViewMatrix._m00_m01_m02, r5.xyz);
  r6.y = dot(g_CameraParameter.m_ViewMatrix._m10_m11_m12, r5.xyz);
  r6.z = dot(g_CameraParameter.m_ViewMatrix._m20_m21_m22, r5.xyz);
  r1.w = dot(r6.xyz, r6.xyz);
  r1.w = rsqrt(r1.w);
  r5.xyz = r6.xyz * r1.www;
  r6.xyzw = g_SamplerGBuffer1_T.SampleLevel(g_SamplerGBuffer1_S_s, r0.xy, 0).xyzw;
  r1.w = r6.x + -r5.w;
  r1.w = g_LightDrawParam.SemiTransparency * r1.w + r5.w;
  r1.w = r1.w * 255 + 0.5;
  r1.w = (uint)r1.w;
  r2.w = 1 + -r6.x;
  r2.w = g_LightDrawParam.SemiTransparency * r2.w + r6.x;
  r3.w = g_ShaderTypeParameter[r1.w].LightingType;
  r7.x = g_ShaderTypeParameter[r1.w].SubSurfaceWidth;
  r7.y = g_ShaderTypeParameter[r1.w].BackScatterPower;
  r8.x = g_ShaderTypeParameter[r1.w].UseSubSurfaceRate;
  r8.y = g_ShaderTypeParameter[r1.w].HairScatterColorShift;
  r8.z = g_ShaderTypeParameter[r1.w].HairSpecularShift.x;
  r8.w = g_ShaderTypeParameter[r1.w].HairSpecularShift.y;
  r9.x = g_ShaderTypeParameter[r1.w].HairSpecularShift.z;
  r9.y = g_ShaderTypeParameter[r1.w].FurLength;
  r9.z = g_ShaderTypeParameter[r1.w].HairRoughnessOffsetRate.x;
  r9.w = g_ShaderTypeParameter[r1.w].HairRoughnessOffsetRate.y;
  r2.w = cmp(0 < r2.w);
  r4.w = cmp((int)r3.w == 2);
  if (r4.w == 0) {
    r1.w = (uint)r1.w >> 5;
    r1.w = cmp((int)r1.w == 1);
    r7.zw = r6.zz * float2(-0.100000001,-0.100000001) + float2(0.400000006,0.479999989);
    r5.w = cmp(r7.w < r6.y);
    r10.xy = float2(-0.0799999982,-0.200000003) + r6.yw;
    r6.x = max(0.100000001, r10.x);
    r5.w = r5.w ? r7.z : r6.x;
    r6.x = saturate(1.25 * r10.y);
    r5.w = r5.w + -r6.y;
    r5.w = r6.x * r5.w + r6.y;
    r7.z = 0.200000003 + -r6.y;
    r6.x = r6.x * r7.z + r6.y;
    r1.w = r1.w ? r5.w : r6.x;
    r10.xyz = g_SamplerGBuffer2_T.SampleLevel(g_SamplerGBuffer2_S_s, r0.xy, 0).xyz;
    r11.xyz = r10.xyz * r10.xyz;
    r5.w = cmp(0 < r9.y);
    r7.xz = cmp(float2(0,0) < r7.yx);
    r6.x = (int)r5.w | (int)r7.x;
    r7.x = cmp(0 < r8.x);
    r12.z = r7.x ? 0 : r6.z;
    r12.y = r6.z;
    r12.xw = float2(0,1);
    r6.xz = r6.xx ? r12.yx : r12.wz;
    r3.w = cmp((int)r3.w == 1);
    r5.w = (int)r5.w | (int)r3.w;
    if (r5.w != 0) {
      r12.xyz = g_SamplerGBuffer4_T.SampleLevel(g_SamplerGBuffer4_S_s, r0.xy, 0).xyz;
      r12.xyz = r12.xyz * float3(2,2,2) + float3(-1,-1,-1);
      r0.x = dot(r12.xyz, r12.xyz);
      r0.x = rsqrt(r0.x);
      r12.xyz = r12.xyz * r0.xxx;
      r11.xyz = r11.xyz * r8.yyy;
    } else {
      r12.xyz = float3(0,0,0);
      r3.w = 0;
    }
    r0.x = r7.z ? 1.000000 : 0;
    r7.xzw = r10.xyz * r10.xyz + float3(-0.0399999991,-0.0399999991,-0.0399999991);
    r7.xzw = r6.zzz * r7.xzw + float3(0.0399999991,0.0399999991,0.0399999991);
  } else {
    r12.xyz = float3(0,0,0);
    r11.xyz = float3(1,1,1);
    r7.xzw = float3(1,1,1);
    r6.x = 1;
    r0.x = 0;
    r1.w = 1;
    r3.w = 0;
  }
  r0.y = saturate(dot(r5.xyz, r4.xyz));
  r5.w = cmp(0 < r0.z);
  r2.w = r2.w ? r5.w : 0;
  r5.w = cmp(0 < r0.y);
  r2.w = r2.w ? r5.w : 0;
  if (r2.w != 0) {
    r2.w = dot(-r1.xyz, -r1.xyz);
    r2.w = rsqrt(r2.w);
    r1.xyz = r2.www * -r1.xyz;
    if (r4.w != 0) {
      r2.w = max(0.00200000009, r6.y);
      r2.w = min(0.99000001, r2.w);
      r2.w = log2(r2.w);
      r5.w = -15 * r2.w;
      r6.y = r6.w * r6.w;
      r2.w = -r2.w * -15 + 10;
      r2.w = r6.y * r2.w + r5.w;
      r2.w = r4.w ? r2.w : 1;
      r5.w = 1 + -r0.y;
      r6.y = dot(-r1.xyz, r5.xyz);
      r6.y = r6.y + r6.y;
      r6.yzw = r5.xyz * -r6.yyy + -r1.xyz;
      r6.y = saturate(dot(r6.yzw, r4.xyz));
      r6.y = log2(r6.y);
      r2.w = r6.y * r2.w;
      r2.w = exp2(r2.w);
      r5.w = r5.w * r5.w;
      r5.w = r5.w * -3 + 3;
      r5.w = min(1, r5.w);
      r6.yzw = r5.www * r2.www;
    } else {
      if (r3.w != 0) {
        r2.w = 1 + -r6.x;
        r3.w = r2.w * r7.y;
        r5.w = saturate(dot(r12.xyz, r1.xyz));
        r6.x = dot(r1.xyz, r4.xyz);
        r8.x = dot(r12.xyz, r4.xyz);
        r8.y = r5.w * -0.156582996 + 1.57079637;
        r9.y = 1 + -r5.w;
        r9.y = sqrt(r9.y);
        r8.y = -r8.y * r9.y + 1.57079637;
        r9.y = abs(r8.x) * -0.156582996 + 1.57079637;
        r10.x = 1 + -abs(r8.x);
        r10.x = sqrt(r10.x);
        r10.y = r10.x * r9.y;
        r10.z = cmp(r8.x >= 0);
        r9.y = -r9.y * r10.x + 3.14159274;
        r9.y = r10.z ? r10.y : r9.y;
        r9.y = 1.57079637 + -r9.y;
        r8.y = -r9.y + r8.y;
        r8.y = 0.5 * abs(r8.y);
        r8.y = cos(r8.y);
        r4.xyz = -r8.xxx * r12.xyz + r4.xyz;
        r10.xyz = -r5.www * r12.xyz + r1.xyz;
        r9.y = dot(r4.xyz, r10.xyz);
        r4.x = dot(r4.xyz, r4.xyz);
        r4.y = dot(r10.xyz, r10.xyz);
        r4.x = r4.x * r4.y + 9.99999975e-005;
        r4.x = rsqrt(r4.x);
        r4.x = r9.y * r4.x;
        r10.xyz = r4.xxx * float3(0.5,-3.6500001,17) + float3(0.5,-3.98000002,-16.7800007);
        r10.x = saturate(r10.x);
        r4.y = sqrt(r10.x);
        r10.xw = float2(1.19000006,0.800000012) / r8.yy;
        r4.z = r8.y * 0.360000014 + r10.x;
        r9.y = r1.w * r1.w;
        r10.x = 1 + -r1.w;
        r9.zw = r9.zw * r10.xx + r1.ww;
        sincos(r8.z, r10.x, r12.x);
        r8.z = r10.x + r10.x;
        r11.w = r12.x * r4.y;
        r12.x = -r5.w * r5.w + 1;
        r12.x = sqrt(r12.x);
        r10.x = r10.x * r5.w;
        r10.x = r11.w * r12.x + r10.x;
        r9.y = r9.y * r4.y;
        r12.xy = float2(1.41421354,3.54490781) * r9.yy;
        r5.w = r8.x + r5.w;
        r8.x = -r8.z * r10.x + r5.w;
        r8.x = r8.x * r8.x;
        r8.x = -0.5 * r8.x;
        r8.z = r12.x * r12.x;
        r8.x = r8.x / r8.z;
        r8.x = 1.44269502 * r8.x;
        r8.x = exp2(r8.x);
        r8.x = r8.x / r12.y;
        r8.x = r8.x * r4.y;
        r8.z = saturate(r6.x * 0.5 + 0.5);
        r8.z = sqrt(r8.z);
        r8.z = 1 + -r8.z;
        r9.y = r8.z * r8.z;
        r9.yzw = r9.yzw * r9.yzw;
        r8.z = r9.y * r8.z;
        r8.z = r8.z * 0.953479409 + 0.0465205684;
        r8.x = r8.z * r8.x;
        r8.x = 0.25 * r8.x;
        r6.x = saturate(-r6.x);
        r2.w = r2.w * r7.y + -1;
        r2.w = r6.x * r2.w + 1;
        r6.x = r5.w + -r8.w;
        r6.x = r6.x * r6.x;
        r6.x = -0.5 * r6.x;
        r8.zw = r9.zw * r9.zw;
        r6.x = r6.x / r8.z;
        r6.x = 1.44269502 * r6.x;
        r6.x = exp2(r6.x);
        r9.yz = float2(2.50662827,2.50662827) * r9.zw;
        r6.x = r6.x / r9.y;
        r4.z = 1 / r4.z;
        r4.x = -r4.x * 0.800000012 + 0.600000024;
        r4.x = r4.z * r4.x + 1;
        r4.x = r4.y * r4.x;
        r4.y = -r4.x * r4.x + 1;
        r4.y = max(0, r4.y);
        r4.y = sqrt(r4.y);
        r4.y = -r8.y * r4.y + 1;
        r7.y = r4.y * r4.y;
        r7.y = r7.y * r7.y;
        r4.y = r7.y * r4.y;
        r4.y = min(1, r4.y);
        r4.y = r4.y * 0.953479409 + 0.0465205684;
        r4.y = 1 + -r4.y;
        r4.xy = r4.xy * r4.zy;
        r4.x = -r4.x * r4.x + 1;
        r4.x = sqrt(r4.x);
        r4.x = 0.5 * r4.x;
        r4.x = r4.x / r8.y;
        r11.xyz = log2(abs(r11.xyz));
        r12.xyz = r11.xyz * r4.xxx;
        r12.xyz = exp2(r12.xyz);
        r12.xyz = min(float3(1,1,1), r12.xyz);
        r4.xz = float2(1.44269502,1.44269502) * r10.yz;
        r4.xz = exp2(r4.xz);
        r4.x = r6.x * r4.x;
        r4.x = r4.x * r4.y;
        r10.xyz = r4.xxx * r12.xyz;
        r10.xyz = r10.xyz * r3.www;
        r10.xyz = r8.xxx * r2.www + r10.xyz;
        r2.w = r5.w + -r9.x;
        r2.w = r2.w * r2.w;
        r2.w = -0.5 * r2.w;
        r2.w = r2.w / r8.w;
        r2.w = 1.44269502 * r2.w;
        r2.w = exp2(r2.w);
        r2.w = r2.w / r9.z;
        r3.w = -r8.y * 0.5 + 1;
        r4.x = r3.w * r3.w;
        r4.x = r4.x * r4.x;
        r3.w = r4.x * r3.w;
        r3.w = min(1, r3.w);
        r3.w = r3.w * 0.953479409 + 0.0465205684;
        r4.x = 1 + -r3.w;
        r4.x = r4.x * r4.x;
        r3.w = r4.x * r3.w;
        r8.xyz = r11.xyz * r10.www;
        r8.xyz = exp2(r8.xyz);
        r8.xyz = min(float3(1,1,1), r8.xyz);
        r2.w = r2.w * r4.z;
        r2.w = r2.w * r3.w;
        r4.xyz = r2.www * r8.xyz + r10.xyz;
        r6.yzw = min(float3(0,0,0), -r4.xyz);
        r6.yzw = -r6.yzw;
      } else {
        r2.w = cmp(0 < r0.x);
        if (r2.w != 0) {
          r2.w = dot(r5.xyz, r1.xyz);
          r4.xyz = r3.xyz * r0.www + r1.xyz;
          r3.w = dot(r4.xyz, r4.xyz);
          r3.w = rsqrt(r3.w);
          r4.xyz = r4.xyz * r3.www;
          r3.w = saturate(dot(r1.xyz, r4.xyz));
          r8.xyz = float3(1,1,1) + -r7.xzw;
          r3.w = 1 + -r3.w;
          r5.w = r3.w * r3.w;
          r5.w = r5.w * r5.w;
          r3.w = r5.w * r3.w;
          r8.xyz = r8.xyz * r3.www + r7.xzw;
          r3.w = saturate(dot(r5.xyz, r4.xyz));
          r4.x = r1.w * r1.w;
          r4.x = max(0.00100000005, r4.x);
          r4.y = r4.x * r4.x;
          r4.z = max(0.00100000005, r4.y);
          r3.w = r3.w * r3.w;
          r5.w = r4.x * r4.x + -1;
          r5.w = r3.w * r5.w + 1;
          r5.w = r5.w * r5.w;
          r5.w = 3.14159274 * r5.w;
          r5.w = rcp(r5.w);
          r4.y = r5.w * r4.y;
          r5.w = r4.z * r4.z;
          r4.z = r4.z * r4.z + -1;
          r3.w = r3.w * r4.z + 1;
          r3.w = r3.w * r3.w;
          r3.w = 3.14159274 * r3.w;
          r3.w = rcp(r3.w);
          r3.w = r5.w * r3.w;
          r4.z = 1 + r1.w;
          r4.z = r4.z * r4.z;
          r5.w = 0.125 * r4.z;
          r4.z = -r4.z * 0.125 + 1;
          r6.x = r0.y * r4.z + r5.w;
          r6.x = rcp(r6.x);
          r6.x = r6.x * r0.y;
          r4.z = abs(r2.w) * r4.z + r5.w;
          r4.z = rcp(r4.z);
          r4.z = r4.z * abs(r2.w);
          r4.z = r6.x * r4.z;
          r4.x = 1 + r4.x;
          r4.x = r4.x * r4.x;
          r5.w = 0.125 * r4.x;
          r4.x = -r4.x * 0.125 + 1;
          r6.x = r0.y * r4.x + r5.w;
          r6.x = rcp(r6.x);
          r6.x = r6.x * r0.y;
          r4.x = abs(r2.w) * r4.x + r5.w;
          r4.x = rcp(r4.x);
          r4.x = r4.x * abs(r2.w);
          r4.x = r6.x * r4.x;
          r0.x = r0.x * -0.150000006 + 1;
          r3.w = r4.x * r3.w;
          r4.x = r4.y * r4.z + -r3.w;
          r0.x = r0.x * r4.x + r3.w;
          r4.xyz = r8.xyz * r0.xxx;
          r0.x = abs(r2.w) * r0.y;
          r0.x = r0.x * 4 + 9.99999994e-009;
          r0.x = rcp(r0.x);
          r6.yzw = r4.xyz * r0.xxx;
        } else {
          r0.x = dot(r5.xyz, r1.xyz);
          r3.xyz = r3.xyz * r0.www + r1.xyz;
          r0.w = dot(r3.xyz, r3.xyz);
          r0.w = rsqrt(r0.w);
          r3.xyz = r3.xyz * r0.www;
          r0.w = saturate(dot(r1.xyz, r3.xyz));
          r1.xyz = float3(1,1,1) + -r7.xzw;
          r0.w = 1 + -r0.w;
          r2.w = r0.w * r0.w;
          r2.w = r2.w * r2.w;
          r0.w = r2.w * r0.w;
          r1.xyz = r1.xyz * r0.www + r7.xzw;
          r0.w = r0.y * abs(r0.x);
          r2.w = saturate(dot(r5.xyz, r3.xyz));
          r3.x = r1.w * r1.w;
          r3.x = max(0.00100000005, r3.x);
          r3.y = r3.x * r3.x;
          r2.w = r2.w * r2.w;
          r3.x = r3.x * r3.x + -1;
          r2.w = r2.w * r3.x + 1;
          r2.w = r2.w * r2.w;
          r2.w = 3.14159274 * r2.w;
          r2.w = rcp(r2.w);
          r2.w = r3.y * r2.w;
          r1.w = 1 + r1.w;
          r1.w = r1.w * r1.w;
          r3.x = 0.125 * r1.w;
          r1.w = -r1.w * 0.125 + 1;
          r3.y = r0.y * r1.w + r3.x;
          r3.y = rcp(r3.y);
          r3.y = r3.y * r0.y;
          r1.w = abs(r0.x) * r1.w + r3.x;
          r1.w = rcp(r1.w);
          r0.x = r1.w * abs(r0.x);
          r0.x = r3.y * r0.x;
          r1.xyz = r2.www * r1.xyz;
          r1.xyz = r1.xyz * r0.xxx;
          r0.x = 4 * r0.w;
          r0.x = rcp(r0.x);
          r1.xyz = r1.xyz * r0.xxx;
          r0.x = cmp(0 >= r0.w);
          r6.yzw = r0.xxx ? float3(0,0,0) : r1.xyz;
        }
      }
    }
    r0.x = 3.14159274 * r0.y;
    r0.w = r4.w ? 1.000000 : 0;
    r1.x = -r0.y * 3.14159274 + 1;
    r0.x = r0.w * r1.x + r0.x;
    r0.x = r0.x * r0.z;
    r1.xyz = r6.yzw * r0.xxx;
    r1.xyz = min(float3(100,100,100), r1.xyz);
  } else {
    r1.xyz = float3(0,0,0);
  }
  r0.x = r0.y * r0.z;
  r0.xyz = g_LightParam.m_DiffuseColor.xyz * r0.xxx;
  r3.xyz = g_LightParam.m_SpecularColor.xyz * r1.xyz;
  r0.w = r1.x + r1.y;
  r0.w = r0.w + r1.z;
  o1.w = 0.333333343 * r0.w;
  r1.xyz = g_SamplerLight_T.Sample(g_SamplerLight_S_s, r2.xyz).xyz;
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
