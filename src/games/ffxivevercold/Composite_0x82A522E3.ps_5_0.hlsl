// Background composite (deferred world: terrain, buildings, not the characters), drawn twice per
// frame into the scene target: albedo * (light diffuse + SH ambient * AO) + specular, with the
// ambient probes (g_AmbientParamArray, up to 64, three blended per pixel) and their cubemap
// reflections (g_SamplerReflectionArray), written as sqrt(color) * m_Misc2.x. Evercold version of the
// game's 0x3ED01E99 (texture registers one lower, g_ShaderTypeParameter a cbuffer).
// Translated from the Evercold dump's disassembly with scripts/asm_to_hlsl.py; the dynamically indexed
// cbuffers are read from copies (probes: composite.hpp at t20, shader types: shader_types.hpp at t30),
// the probe selection and the material index rewritten with int variables (fxc flushes small integers
// stored as floats, see the FFXIV mod's HANDOVER.md). The only change to the game's result: screen
// space reflections replace the cubemap reflection where their rays hit (ssr_sample.hlsli, ssr.hpp).
// Replaced while SSR or the A/B setting "Replace Composite (Debug)" is on (addon.cpp).

#include "./ssr_sample.hlsli"

cbuffer g_CommonParameter : register(b0)
{
  struct
  {
    float4 m_RenderTarget;
    float4 m_Viewport;
    float4 m_Misc;
    float4 m_Misc2;
  } g_CommonParameter;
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
  } g_CameraParameter;
}

// g_AmbientParamArray: the header from the cbuffer itself, the probes (12 rows each from row 4) from
// a copy of the whole cbuffer as rows (composite.hpp).
cbuffer g_AmbientParamArray : register(b2)
{
  uint param_num;
  float sky_sh_recip_scale;
  float2 ambient_header_unused;
  float4 sky_sh[3];
}

StructuredBuffer<float4> cb2 : register(t20);

// g_ShaderTypeParameter (b3): copy of the cbuffer, bound by the addon
StructuredBuffer<float4> cb3 : register(t30);

cbuffer g_BGAmbientParameter : register(b4)
{
  float4 g_BGAmbientParameter;
}

SamplerState g_SamplerReflectionArray_S_s : register(s0);
SamplerState g_SamplerOcclusion_S_s : register(s1);
SamplerState g_SamplerLightDiffuse_S_s : register(s2);
SamplerState g_SamplerLightSpecular_S_s : register(s3);
SamplerState g_SamplerGBuffer_S_s : register(s4);
SamplerState g_SamplerGBuffer1_S_s : register(s5);
SamplerState g_SamplerGBuffer2_S_s : register(s6);
SamplerState g_SamplerGBuffer3_S_s : register(s7);
SamplerState g_SamplerGBuffer4_S_s : register(s8);
SamplerState g_SamplerViewPosition_S_s : register(s9);
TextureCubeArray<float4> g_SamplerReflectionArray_T : register(t0);
Texture2D<float4> g_SamplerOcclusion_T : register(t1);
Texture2D<float4> g_SamplerLightDiffuse_T : register(t2);
Texture2D<float4> g_SamplerLightSpecular_T : register(t3);
Texture2D<float4> g_SamplerGBuffer_T : register(t4);
Texture2D<float4> g_SamplerGBuffer1_T : register(t5);
Texture2D<float4> g_SamplerGBuffer2_T : register(t6);
Texture2D<float4> g_SamplerGBuffer3_T : register(t7);
Texture2D<float4> g_SamplerGBuffer4_T : register(t8);
Texture2D<float4> g_SamplerViewPosition_T : register(t9);

#define cmp -

void main(
  float4 v0 : SV_POSITION0,
  out float4 o0 : SV_TARGET0)
{
  float4 r0 = 0, r1 = 0, r2 = 0, r3 = 0, r4 = 0, r5 = 0, r6 = 0, r7 = 0, r8 = 0, r9 = 0, r10 = 0, r11 = 0, r12 = 0, r13 = 0, r14 = 0, r15 = 0, r16 = 0;
  float4 x0[12] = (float4[12])0;  // x.y.z.w: only .x used
  o0 = 0;
  r0.xy = v0.xy * g_CommonParameter.m_RenderTarget.xy + g_CommonParameter.m_RenderTarget.zw;
  r1.xyz = g_SamplerViewPosition_T.Sample(g_SamplerViewPosition_S_s, r0.xy).xyz;
  r0.z = dot(-r1.xyz, -r1.xyz);
  r0.z = rsqrt(r0.z);
  r2.xyz = r0.zzz * -r1.xyz;
  r3.xyzw = g_SamplerGBuffer_T.Sample(g_SamplerGBuffer_S_s, r0.xy).xyzw;
  r4.xyzw = g_SamplerGBuffer1_T.Sample(g_SamplerGBuffer1_S_s, r0.xy).xyzw;
  r5.xyz = g_SamplerGBuffer2_T.Sample(g_SamplerGBuffer2_S_s, r0.xy).xyz;
  r0.zw = g_SamplerGBuffer3_T.Sample(g_SamplerGBuffer3_S_s, r0.xy).zw;
  r6.xyzw = g_SamplerGBuffer4_T.Sample(g_SamplerGBuffer4_S_s, r0.xy).xyzw;
  r7.xyz = r5.xyz * r5.xyz;
  r6.xyz = r6.xyz * r6.xyz;
  const int shader_type_row = (int)((uint)(r3.w * 255.0 + 0.5) << 3);  // int variable, see the probe selection
  r3.xyz = r3.xyz + (float3)(-0.5);
  r8.x = dot(g_CameraParameter.m_ViewMatrix._m00_m01_m02, r3.xyz);
  r8.y = dot(g_CameraParameter.m_ViewMatrix._m10_m11_m12, r3.xyz);
  r8.z = dot(g_CameraParameter.m_ViewMatrix._m20_m21_m22, r3.xyz);
  r3.x = dot(r8.xyz, r8.xyz);
  r3.x = rsqrt(r3.x);
  r3.xyz = r3.xxx * r8.xyz;
  r8.x = abs(r0.z);
  r0.z = asfloat(-(int)(0.0 < cb3[shader_type_row + 3].x));
  r5.w = asfloat(-(int)(0.0 < cb3[shader_type_row].w));
  r0.z = asfloat(asuint(r0.z) | asuint(r5.w));
  r5.w = asfloat(-(int)(0.0 < cb3[shader_type_row + 1].w));
  r0.z = asfloat(asuint(r0.z) | asuint(r5.w));
  r0.z = (asuint(r0.z) != 0u) ? asfloat(0x00000000) : r4.z;
  r9.xy = r4.xy * float2(1.00393701, 0.699999988);
  r4.z = r4.w * 255.0 + 0.5;
  r4.z = asfloat((uint)(r4.z));
  r4.z = asfloat(asuint(r4.z) & 127u);
  r4.z = (float)(asuint(r4.z));
  r4.w = asfloat(-(int)(0.0 >= r6.w));
  r5.w = asfloat(-(int)(r4.x >= 1.0));
  r9.xzw = (asuint(r5.www) != (uint3)0) ? r6.xyz : r9.xxx;
  r6.xyzw = (asuint(r4.wwww) != (uint4)0) ? (float4)(asfloat(0x00000000)) : r6.xyzw;
  r9.xzw = (asuint(r4.www) != (uint3)0) ? r9.xzw : r4.xxx;
  r4.x = r4.z * 0.0224970002;
  r4.x = min(r4.x, 1.0);
  r4.x = r9.y * r4.x;
  r10.xyz = r7.xyz * r7.xyz + -r7.xyz;
  r7.xyz = r4.xxx * r10.xyz + r7.xyz;
  r4.x = r4.z * 0.00787399989 + -0.200000003;
  r4.x = r4.x * 1.25;
  r4.x = max(r4.x, 0.0);
  r10.xyz = r9.xzw * r9.xzw;
  r10.xyz = r10.xyz * r10.xyz;
  r10.xyz = r9.xzw * r10.xyz;
  r10.xyz = r4.xxx * r10.xyz;
  r4.z = -r0.z + 1.0;
  r9.xyz = saturate(r4.zzz * r10.xyz + r9.xzw);
  r4.w = -r4.y + 0.200000003;
  r4.x = r4.x * r4.w + r4.y;
  r10.xyz = r9.xyz * cb3[shader_type_row + 1].xxx;
  r4.y = dot(r7.xyz, float3(0.298909992, 0.586610019, 0.114480004));
  r4.y = r4.y + 0.00100000005;
  r11.xyz = r7.xyz / r4.yyy;
  r11.xyz = r11.xyz + (float3)(-1.0);
  r11.xyz = cb3[shader_type_row + 1].yyy * r11.xyz + (float3)(1.0);
  r10.xyz = r10.xyz * r11.xyz;
  r4.y = dot(r3.xyz, r2.xyz);
  r4.w = saturate(r4.y);
  r4.w = -r4.w + 1.0;
  r2.w = max(0.00999999978, cb3[shader_type_row + 1].z);
  r4.w = log2(r4.w);
  r2.w = r2.w * r4.w;
  r2.w = exp2(r2.w);
  r7.xyz = r10.xyz * r2.www + r7.xyz;
  r7.xyz = r4.zzz * r7.xyz;
  r5.xyz = r5.xyz * r5.xyz + (float3)(-0.0399999991);
  r5.xyz = r0.zzz * r5.xyz + (float3)(0.0399999991);
  // Probe selection, up to three probes (slot: probe index; x0[slot * 4 + 1..3]: weight, sky
  // visibility, sky visibility scale term). Probe indices live in int variables here, not in the
  // float registers of the translation (fxc flushes small integers stored as floats to 0).
  const int probe_last = (int)param_num - 1;
  int probe_of_slot[3] = { probe_last, probe_last, probe_last };
  x0[1].x = 1.0;
  x0[3].x = r8.x;
  x0[2].x = 1.0;
  x0[5].x = 1.0;
  x0[6].x = 1.0;
  x0[7].x = r8.x;
  x0[10].x = 1.0;
  x0[11].x = r8.x;
  r2.w = r8.x * r8.x;
  r4.z = -r8.x + 1.0;
  r1.w = 1.0;
  r10.w = 1.0;
  r11.x = asfloat(0x00000000);
  r8.z = 1.0;
  int slot = 0;
  [loop] for (int probe = 0; probe < 64; ++probe) {
    [branch] if ((uint)probe >= (uint)probe_last) break;
    const int row = probe * 12;
    const uint env_space_type = asuint(cb2[row + 14].w);
    [branch] if (env_space_type != 0u) {
      r13.x = dot(cb2[row + 10].xyzw, r1.xyzw);
      r13.y = dot(cb2[row + 11].xyzw, r1.xyzw);
      r13.z = dot(cb2[row + 12].xyzw, r1.xyzw);
      r14.xyz = asfloat(-(int3)(r13.xyz >= (float3)(0.0)));
      r14.xyz = asfloat(asuint(r14.xyz) & (uint3)(0x3f800000u));
      r15.x = -cb2[row + 13].x + cb2[row + 13].w;
      r15.yz = -cb2[row + 13].yz + cb2[row + 14].xy;
      r14.xyz = r15.xyz * r14.xyz + cb2[row + 13].xyz;
      r15.xyz = -abs(r13.xyz) + (float3)(1.0);
      r10.xyz = r14.xyz * r15.xyz;
      r10.xy = min(r10.zw, r10.xy);
      r8.y = min(r10.y, r10.x);
      [branch] if (0.0 >= r8.y) continue;
      [branch] if (env_space_type == 1u) {
        r5.w = dot(abs(r13.xyz), abs(r13.xyz));
        [branch] if (r5.w >= 1.0) continue;
        r5.w = sqrt(r5.w);
        r15.xyz = abs(r13.xyz) / r5.www;
        r16.xyz = (float3)(1.0) / r14.xyz;
        r7.w = dot(r16.xyz, r15.xyz);
        r5.w = -r5.w + 1.0;
        r8.y = saturate(r5.w / r7.w);
      } else {
        [branch] if (env_space_type == 3u) {
          r5.w = dot(abs(r13.xz), abs(r13.xz));
          [branch] if (r5.w >= 1.0) continue;
          r5.w = sqrt(r5.w);
          r10.xz = abs(r13.xz) / r5.ww;
          r12.zw = (float2)(1.0) / r14.xz;
          r7.w = dot(r12.zw, r10.xz);
          r5.w = -r5.w + 1.0;
          r5.w = r5.w / r7.w;
          r8.y = min(r10.y, r5.w);
        }
      }
    } else {
      r8.y = 1.0;
    }
    r5.w = 1.0 + -cb2[row + 9].z;
    r5.w = r5.w * cb2[row + 8].w;
    const bool low_sky_visibility = r5.w < 0.5;
    r7.w = -r2.w * cb2[row + 15].x + 1.0;
    r11.z = r7.w * r8.y;
    r11.y = cb2[row + 15].x * r4.z + r8.x;
    r10.xyz = low_sky_visibility ? r11.xyz : r8.zxy;
    [branch] if (0.0 >= r10.z) continue;
    probe_of_slot[slot] = probe;
    x0[slot * 4 + 1].x = r10.z;
    x0[slot * 4 + 2].x = r10.x;
    x0[slot * 4 + 3].x = r10.y;
    ++slot;
    [branch] if (slot >= 3 || r10.z >= 1.0) break;
  }
  r10.x = x0[1].x;
  r1.w = x0[5].x;
  r2.w = r8.x * g_BGAmbientParameter.w;
  r2.w = min(r2.w, 1.0);
  r4.z = x0[3].x;
  r4.w = x0[7].x;
  r5.w = x0[11].x;
  r2.w = -r2.w + 1.0;
  r8.x = x0[2].x;
  r8.y = x0[6].x;
  r8.z = x0[10].x;
  r8.xyz = -r2.www * r8.yxz + (float3)(1.0);
  r2.w = -r10.x + 1.0;
  r10.y = r1.w * r2.w;
  r10.z = -r1.w * r2.w + r2.w;
  const int row0 = probe_of_slot[0] * 12;
  const int row1 = probe_of_slot[1] * 12;
  const int row2 = probe_of_slot[2] * 12;
  r11.x = cb2[row0 + 15].y;
  r11.y = cb2[row1 + 15].y;
  r11.z = cb2[row2 + 15].y;
  r2.w = dot(r11.xyz, r10.xyz);
  r0.w = r0.w * r2.w;
  r10.yz = g_SamplerOcclusion_T.Sample(g_SamplerOcclusion_S_s, r0.xy).xw;
  r2.w = -r10.z + 1.0;
  r7.w = r10.y * r10.y + -1.0;
  r0.w = r0.w * r7.w + 1.0;
  r0.w = min(r2.w, r0.w);
  r9.xyz = r2.www * r9.xyz;
  r10.yzw = g_SamplerLightDiffuse_T.Sample(g_SamplerLightDiffuse_S_s, r0.xy).xyz;
  r10.yzw = r2.www * r10.yzw;
  r11.xyz = g_SamplerLightSpecular_T.Sample(g_SamplerLightSpecular_S_s, r0.xy).xyz;
  r0.x = cb2[row0 + 8].x * r1.z + cb2[row0 + 8].y;
  r0.x = r0.x * abs(r0.x);
  r0.x = max(r0.x, cb2[row0 + 8].z);
  r0.x = min(r0.x, 1.0);
  r3.w = 1.0;
  r12.x = saturate(dot(r3.xyzw, cb2[row0 + 4].xyzw));
  r12.y = saturate(dot(r3.xyzw, cb2[row0 + 5].xyzw));
  r12.z = saturate(dot(r3.xyzw, cb2[row0 + 6].xyzw));
  r12.xyz = r12.xyz * cb2[row0 + 7].www;
  r12.xyz = r0.xxx * r12.xyz;
  r13.xyz = r4.zzz * r12.xyz;
  r0.x = asfloat(-(int)(r10.x < 1.0));
  [branch] if (asuint(r0.x) != 0u) {
    r0.y = cb2[row1 + 8].x * r1.z + cb2[row1 + 8].y;
    r0.y = r0.y * abs(r0.y);
    r0.y = max(r0.y, cb2[row1 + 8].z);
    r0.y = min(r0.y, 1.0);
    r14.x = saturate(dot(r3.xyzw, cb2[row1 + 4].xyzw));
    r14.y = saturate(dot(r3.xyzw, cb2[row1 + 5].xyzw));
    r14.z = saturate(dot(r3.xyzw, cb2[row1 + 6].xyzw));
    r14.xyz = r14.xyz * cb2[row1 + 7].www;
    r14.xyz = r0.yyy * r14.xyz;
    r15.xyz = r4.www * r14.xyz;
    r0.y = asfloat(-(int)(r1.w < 1.0));
    [branch] if (asuint(r0.y) != 0u) {
      r0.y = cb2[row2 + 8].x * r1.z + cb2[row2 + 8].y;
      r0.y = r0.y * abs(r0.y);
      r0.y = max(r0.y, cb2[row2 + 8].z);
      r0.y = min(r0.y, 1.0);
      r16.x = saturate(dot(r3.xyzw, cb2[row2 + 4].xyzw));
      r16.y = saturate(dot(r3.xyzw, cb2[row2 + 5].xyzw));
      r16.z = saturate(dot(r3.xyzw, cb2[row2 + 6].xyzw));
      r16.xyz = r16.xyz * cb2[row2 + 7].www;
      r16.xyz = r0.yyy * r16.xyz;
      r16.xyz = r5.www * r16.xyz;
      r14.xyz = r14.xyz * r4.www + -r16.xyz;
      r15.xyz = r1.www * r14.xyz + r16.xyz;
      r0.y = -r8.z + r8.x;
      r8.x = r1.w * r0.y + r8.z;
    }
    r12.xyz = r12.xyz * r4.zzz + -r15.xyz;
    r13.xyz = r10.xxx * r12.xyz + r15.xyz;
    r0.y = -r8.x + r8.y;
    r8.y = r10.x * r0.y + r8.x;
  }
  r8.xzw = r13.xyz + -g_BGAmbientParameter.xyz;
  r8.xyz = r8.yyy * r8.xzw + g_BGAmbientParameter.xyz;
  r0.y = dot(-r2.xyz, r3.xyz);
  r0.y = r0.y + r0.y;
  const float3 view_normal = r3.xyz;  // for the SSR's grazing stretch below
  r2.xyz = r3.xyz * -r0.yyy + -r2.xyz;
  const float surface_roughness = r4.x;  // for the SSR's specular occlusion below
  r0.y = -r4.x + 1.0;
  r1.z = -r0.y * r0.y + 1.0;
  r1.z = r1.z * 6.0;
  r2.w = 1.0;
  r3.x = saturate(dot(r2.xyzw, cb2[row0 + 4].xyzw));
  r3.y = saturate(dot(r2.xyzw, cb2[row0 + 5].xyzw));
  r3.z = saturate(dot(r2.xyzw, cb2[row0 + 6].xyzw));
  r12.xyz = r3.xyz * cb2[row0 + 7].www;
  r13.x = saturate(dot(r2.xyzw, sky_sh[0].xyzw));
  r13.y = saturate(dot(r2.xyzw, sky_sh[1].xyzw));
  r13.z = saturate(dot(r2.xyzw, sky_sh[2].xyzw));
  r13.xyz = r13.xyz * sky_sh_recip_scale;
  r3.w = dot(r12.xyz, float3(0.298909992, 0.586610019, 0.114480004));
  r4.x = dot(r13.xyz, float3(0.298909992, 0.586610019, 0.114480004));
  r3.w = r3.w + 0.00100000005;
  r3.w = r4.x / r3.w;
  r3.w = min(r3.w, 0.5);
  r3.xyz = cb2[row0 + 7].www * r3.xyz + -r13.xyz;
  r3.xyz = r3.www * r3.xyz + r13.xyz;
  r14.x = dot(g_CameraParameter.m_InverseViewMatrix._m00_m01_m02, r2.xyz);
  r14.y = dot(g_CameraParameter.m_InverseViewMatrix._m10_m11_m12, r2.xyz);
  r14.z = dot(g_CameraParameter.m_InverseViewMatrix._m20_m21_m22, r2.xyz);
  r3.w = dot(r14.xyz, r14.xyz);
  r3.w = rsqrt(r3.w);
  r14.xyz = r3.www * r14.xyz;
  r14.w = 0.100000001 + cb2[row0 + 9].w;
  r15.xyzw = g_SamplerReflectionArray_T.SampleLevel(g_SamplerReflectionArray_S_s, r14.xyzw, r1.z).xyzw;
  r15.xyz = r15.xyz * r15.xyz;
  r3.w = r15.w + 9.99999975e-05;
  r15.xyz = r15.xyz / r3.www;
  r15.xyz = r15.xyz * cb2[row0 + 9].xxx + cb2[row0 + 9].yyy;
  r12.xyz = r12.xyz * r15.xyz + -r3.xyz;
  r12.xyz = r15.www * r12.xyz + r3.xyz;
  r12.xyz = r4.zzz * r12.xyz;
  r15.xyz = -r3.xyz + r15.xyz;
  r3.xyz = r15.www * r15.xyz + r3.xyz;
  r15.xyz = r12.xyz * (float3)(2.35619402);
  r3.xyz = -r12.xyz * (float3)(2.35619402) + r3.xyz;
  r3.xyz = cb2[row0 + 9].zzz * r3.xyz + r15.xyz;
  [branch] if (asuint(r0.x) != 0u) {
    r12.x = saturate(dot(r2.xyzw, cb2[row1 + 4].xyzw));
    r12.y = saturate(dot(r2.xyzw, cb2[row1 + 5].xyzw));
    r12.z = saturate(dot(r2.xyzw, cb2[row1 + 6].xyzw));
    r15.xyz = r12.xyz * cb2[row1 + 7].www;
    r0.x = dot(r15.xyz, float3(0.298909992, 0.586610019, 0.114480004));
    r0.x = r0.x + 0.00100000005;
    r0.x = r4.x / r0.x;
    r0.x = min(r0.x, 0.5);
    r12.xyz = cb2[row1 + 7].www * r12.xyz + -r13.xyz;
    r12.xyz = r0.xxx * r12.xyz + r13.xyz;
    r14.w = 0.100000001 + cb2[row1 + 9].w;
    r16.xyzw = g_SamplerReflectionArray_T.SampleLevel(g_SamplerReflectionArray_S_s, r14.xyzw, r1.z).xyzw;
    r16.xyz = r16.xyz * r16.xyz;
    r0.x = r16.w + 9.99999975e-05;
    r16.xyz = r16.xyz / r0.xxx;
    r16.xyz = r16.xyz * cb2[row1 + 9].xxx + cb2[row1 + 9].yyy;
    r15.xyz = r15.xyz * r16.xyz + -r12.xyz;
    r15.xyz = r16.www * r15.xyz + r12.xyz;
    r15.xyz = r4.www * r15.xyz;
    r16.xyz = -r12.xyz + r16.xyz;
    r12.xyz = r16.www * r16.xyz + r12.xyz;
    r16.xyz = r15.xyz * (float3)(2.35619402);
    r12.xyz = -r15.xyz * (float3)(2.35619402) + r12.xyz;
    r12.xyz = cb2[row1 + 9].zzz * r12.xyz + r16.xyz;
    r0.x = asfloat(-(int)(r1.w < 1.0));
    [branch] if (asuint(r0.x) != 0u) {
      r15.x = saturate(dot(r2.xyzw, cb2[row2 + 4].xyzw));
      r15.y = saturate(dot(r2.xyzw, cb2[row2 + 5].xyzw));
      r15.z = saturate(dot(r2.xyzw, cb2[row2 + 6].xyzw));
      r2.xyz = r15.xyz * cb2[row2 + 7].www;
      r0.x = dot(r2.xyz, float3(0.298909992, 0.586610019, 0.114480004));
      r0.x = r0.x + 0.00100000005;
      r0.x = r4.x / r0.x;
      r0.x = min(r0.x, 0.5);
      r4.xzw = cb2[row2 + 7].www * r15.xyz + -r13.xyz;
      r4.xzw = r0.xxx * r4.xzw + r13.xyz;
      r14.w = 0.100000001 + cb2[row2 + 9].w;
      r13.xyzw = g_SamplerReflectionArray_T.SampleLevel(g_SamplerReflectionArray_S_s, r14.xyzw, r1.z).xyzw;
      r13.xyz = r13.xyz * r13.xyz;
      r0.x = r13.w + 9.99999975e-05;
      r13.xyz = r13.xyz / r0.xxx;
      r13.xyz = r13.xyz * cb2[row2 + 9].xxx + cb2[row2 + 9].yyy;
      r2.xyz = r2.xyz * r13.xyz + -r4.xzw;
      r2.xyz = r13.www * r2.xyz + r4.xzw;
      r2.xyz = r5.www * r2.xyz;
      r13.xyz = -r4.xzw + r13.xyz;
      r4.xzw = r13.www * r13.xyz + r4.xzw;
      r13.xyz = r2.xyz * (float3)(2.35619402);
      r2.xyz = -r2.xyz * (float3)(2.35619402) + r4.xzw;
      r1.xyz = cb2[row2 + 9].zzz * r2.xyz + r13.xyz;
      r2.xyz = -r1.xyz + r12.xyz;
      r12.xyz = r1.www * r2.xyz + r1.xyz;
    }
    r1.xyz = r3.xyz + -r12.xyz;
    r3.xyz = r10.xxx * r1.xyz + r12.xyz;
  }
  r0.xyz = max(r5.xyz, r0.yyy);
  r0.xyz = -r5.xyz + r0.xyz;
  r1.x = -abs(r4.y) + 1.0;
  r1.y = r1.x * r1.x;
  r1.y = r1.y * r1.y;
  r1.x = r1.x * r1.y;
  r0.xyz = r0.xyz * r1.xxx + r5.xyz;
  const float3 fresnel = r0.xyz;
  r0.xyz = r0.xyz * r3.xyz;
  r1.xyz = r10.yzw * (float3)(0.333332986);
  r1.x = dot(r1.xyz, (float3)(1.0));
  r1.x = saturate(r1.x * 3.0);
  r1.x = r1.x * 0.649999976 + 0.349999994;
  r0.xyz = r0.xyz * r1.xxx;
  // Screen space reflections: where a ray hit, the scene it hit replaces the probe's environment
  // (cubemap and SH blend, r3) and the damping of reflections in unlit places (0.35 + 0.65 *
  // diffuse light) that stands in for the occlusion the cubemap doesn't know. The specular
  // occlusion (r0.w: SSAO squared, sky occlusion) applies to a hit only by roughness: a traced hit
  // already knows what is in the way, a rough lobe still reaches into the occluded directions.
  // Fresnel and the specular color (r9.xyz) still apply.
  const float4 ssr = SsrSample(int2(v0.xy), view_normal, r4.y, surface_roughness);
  const float ssr_occlusion = lerp(1.0, r0.w, surface_roughness);
  r1.xyz = r8.xyz * r0.www + r10.yzw;
  r0.xyz = lerp(r0.xyz * r0.www, fresnel * ssr.rgb * ssr_occlusion, ssr.a * CUSTOM_SSR_STRENGTH) + r11.xyz;
  r0.xyz = r9.xyz * r0.xyz;
  r1.xyz = r7.xyz * r1.xyz + r0.xyz;
  r1.xyz = r6.xyz + r1.xyz;
  r2.xyz = r6.www * r6.xyz;
  r2.xyz = r2.xyz * g_CommonParameter.m_Misc.yyy;
  r0.xyz = g_CommonParameter.m_Misc.xxx * r0.zxy + r2.zxy;
  r2.xy = r0.yz;
  r2.zw = r1.xy;
  r0.yw = float2(asfloat(0x00000000), 0.00100000005);
  r0.z = r1.z;
  r0.xyzw = max(r0.xyzw, r2.xyzw);
  r0.xy = max(r0.yw, r0.xz);
  r1.w = r0.x / r0.y;
  r0.xyzw = max(r1.xyzw, (float4)(0.0));
  if (CUSTOM_SSR != 0.f && CUSTOM_SSR_DEBUG != 0.f) r0.xyz = ssr.rgb * ssr.a;
  r0.xyz = sqrt(r0.xyz);
  o0.xyz = r0.xyz * g_CommonParameter.m_Misc2.xxx;
  o0.w = r0.w;
  return;
}
