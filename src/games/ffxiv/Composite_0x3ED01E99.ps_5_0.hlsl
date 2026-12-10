// Background composite (deferred world: terrain, buildings, not the characters), drawn twice per
// frame into the scene target: albedo * (light diffuse + SH ambient * AO) + specular, with the
// ambient probes (g_AmbientParamArray, up to 64, three blended per pixel) and their cubemap
// reflections (g_SamplerReflectionArray), written as sqrt(color) * m_Misc2.x.
// Translated from the Dec 2026 dump's disassembly with scripts/asm_to_hlsl.py (3Dmigoto breaks its
// dynamically indexed cbuffer loop); unchanged so far. Groundwork for screen space reflections,
// which will replace the cubemap reflection where they hit. Replaced only while the A/B setting
// "Replace Composite (Debug)" is on (addon.cpp).

struct ShaderTypeParameter
{
  uint LightingType;
  uint SubSurfaceProfileID;
  float SubSurfaceWidth;
  float BackScatterPower;
  float SheenRate;
  float SheenTintRate;
  float SheenAperture;
  float UseSubSurfaceRate;
  float HairScatterColorShift;
  float3 HairSpecularShift;
  float FurLength;
  float2 HairRoughnessOffsetRate;
  float SubSurfacePower;
  float4 Reserve[4];
};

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

cbuffer g_AmbientParamArray : register(b2)
{
  float4 cb2[772];
}

cbuffer g_BGAmbientParameter : register(b3)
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
Texture2D<float4> g_SamplerLightDiffuse_T : register(t3);
Texture2D<float4> g_SamplerLightSpecular_T : register(t4);
Texture2D<float4> g_SamplerGBuffer_T : register(t5);
Texture2D<float4> g_SamplerGBuffer1_T : register(t6);
Texture2D<float4> g_SamplerGBuffer2_T : register(t7);
Texture2D<float4> g_SamplerGBuffer3_T : register(t8);
Texture2D<float4> g_SamplerGBuffer4_T : register(t9);
Texture2D<float4> g_SamplerViewPosition_T : register(t10);
StructuredBuffer<ShaderTypeParameter> g_ShaderTypeParameter : register(t2);

#define cmp -

void main(
  float4 v0 : SV_POSITION0,
  out float4 o0 : SV_TARGET0)
{
  float4 r0 = 0, r1 = 0, r2 = 0, r3 = 0, r4 = 0, r5 = 0, r6 = 0, r7 = 0, r8 = 0, r9 = 0, r10 = 0, r11 = 0, r12 = 0, r13 = 0, r14 = 0, r15 = 0, r16 = 0;
  float4 x0[12] = (float4[12])0;
  o0 = 0;
  r0.xy = v0.xy * g_CommonParameter.m_RenderTarget.xy + g_CommonParameter.m_RenderTarget.zw;
  r1.xyz = g_SamplerViewPosition_T.Sample(g_SamplerViewPosition_S_s, r0.xy).xyz;
  r0.z = dot(-r1.xyz, -r1.xyz);
  r0.z = rsqrt(r0.z);
  r2.xyz = r0.zzz * -r1.xyz;
  r3.xyzw = g_SamplerGBuffer_T.Sample(g_SamplerGBuffer_S_s, r0.xy).xyzw;
  r4.xyzw = g_SamplerGBuffer1_T.Sample(g_SamplerGBuffer1_S_s, r0.xy).xyzw;
  r5.xyz = g_SamplerGBuffer2_T.Sample(g_SamplerGBuffer2_S_s, r0.xy).xyz;
  r6.zw = g_SamplerGBuffer3_T.Sample(g_SamplerGBuffer3_S_s, r0.xy).zw;
  r7.xyzw = g_SamplerGBuffer4_T.Sample(g_SamplerGBuffer4_S_s, r0.xy).xyzw;
  r8.xyz = r5.xyz * r5.xyz;
  r7.xyz = r7.xyz * r7.xyz;
  r0.z = r3.w * 255.0 + 0.5;
  r0.z = asfloat((uint)(r0.z));
  r9.xyzw = asfloat(uint4(asuint(g_ShaderTypeParameter[asuint(r0.z)].BackScatterPower), asuint(g_ShaderTypeParameter[asuint(r0.z)].SheenRate), asuint(g_ShaderTypeParameter[asuint(r0.z)].SheenTintRate), asuint(g_ShaderTypeParameter[asuint(r0.z)].SheenAperture)));
  r0.w = asfloat(asuint(g_ShaderTypeParameter[asuint(r0.z)].UseSubSurfaceRate));
  r0.z = asfloat(asuint(g_ShaderTypeParameter[asuint(r0.z)].FurLength));
  r3.xyz = r3.xyz + (float3)(-0.5);
  r10.x = dot(g_CameraParameter.m_ViewMatrix._m00_m01_m02, r3.xyz);
  r10.y = dot(g_CameraParameter.m_ViewMatrix._m10_m11_m12, r3.xyz);
  r10.z = dot(g_CameraParameter.m_ViewMatrix._m20_m21_m22, r3.xyz);
  r2.w = dot(r10.xyz, r10.xyz);
  r2.w = rsqrt(r2.w);
  r3.xyz = r2.www * r10.xyz;
  r0.zw = asfloat(-(int2)((float2)(0.0) < r0.zw));
  r2.w = asfloat(-(int)(0.0 < r9.x));
  r0.z = asfloat(asuint(r0.z) | asuint(r2.w));
  r0.z = asfloat(asuint(r0.z) | asuint(r0.w));
  r0.z = (asuint(r0.z) != 0u) ? asfloat(0x00000000) : r4.z;
  r0.w = asfloat(-(int)(0.0 >= r7.w));
  r2.w = asfloat(-(int)(r4.x >= 1.0));
  r10.xyz = r4.wxy * float3(2.85714293, 1.00393701, 0.699999988);
  r11.xyz = (asuint(r2.www) != (uint3)0) ? r7.xyz : r10.yyy;
  r7.xyzw = (asuint(r0.wwww) != (uint4)0) ? (float4)(asfloat(0x00000000)) : r7.xyzw;
  r11.xyz = (asuint(r0.www) != (uint3)0) ? r11.xyz : r4.xxx;
  r10.x = saturate(r10.x);
  r0.w = r10.z * r10.x;
  r10.xyz = r8.xyz * r8.xyz + -r8.xyz;
  r8.xyz = r0.www * r10.xyz + r8.xyz;
  r0.w = r4.w + -0.200000003;
  r0.w = saturate(r0.w * 1.25);
  r4.xzw = r11.xyz * r11.xyz;
  r4.xzw = r4.xzw * r4.xzw;
  r4.xzw = r4.xzw * r11.xyz;
  r4.xzw = r0.www * r4.xzw;
  r2.w = -r0.z + 1.0;
  r4.xzw = saturate(r2.www * r4.xzw + r11.xyz);
  r5.w = -r4.y + 0.200000003;
  r0.w = r0.w * r5.w + r4.y;
  r10.xyz = r4.xzw * r9.yyy;
  r4.y = dot(r8.xyz, float3(0.298909992, 0.586610019, 0.114480004));
  r4.y = r4.y + 0.00100000005;
  r11.xyz = r8.xyz / r4.yyy;
  r11.xyz = r11.xyz + (float3)(-1.0);
  r9.xyz = r9.zzz * r11.xyz + (float3)(1.0);
  r9.xyz = r10.xyz * r9.xyz;
  r4.y = dot(r3.xyz, r2.xyz);
  r5.w = saturate(r4.y);
  r5.w = -r5.w + 1.0;
  r8.w = max(r9.w, 0.00999999978);
  r5.w = log2(r5.w);
  r5.w = r5.w * r8.w;
  r5.w = exp2(r5.w);
  r8.xyz = r9.xyz * r5.www + r8.xyz;
  r8.xyz = r2.www * r8.xyz;
  r5.xyz = r5.xyz * r5.xyz + (float3)(-0.0399999991);
  r5.xyz = r0.zzz * r5.xyz + (float3)(0.0399999991);
  r0.z = asfloat(asint(cb2[0].x) + (int)0xffffffff);
  x0[0].x = r0.z;
  x0[1].x = 1.0;
  x0[3].x = r6.z;
  x0[2].x = 1.0;
  x0[4].x = r0.z;
  x0[5].x = 1.0;
  x0[6].x = 1.0;
  x0[7].x = r6.z;
  x0[8].x = r0.z;
  x0[10].x = 1.0;
  x0[11].x = r6.z;
  r2.w = r6.z * r6.z;
  r5.w = -r6.z + 1.0;
  r1.w = 1.0;
  r9.w = 1.0;
  r10.x = asfloat(0x00000000);
  r6.y = 1.0;
  r11.xy = (float2)(asfloat(0x00000000));
  [loop] while (true) {
    r8.w = asfloat(-(int)(asuint(r11.x) >= 64u));
    [branch] if (asuint(r8.w) != 0u) break;
    r8.w = asfloat(-(int)(asuint(r11.x) >= asuint(r0.z)));
    [branch] if (asuint(r8.w) != 0u) {
      break;
    }
    r8.w = asfloat(asint(r11.x) * 12);
    [branch] if (asuint(cb2[asint(r8.w) + 14].w) != 0u) {
      r12.x = dot(cb2[asint(r8.w) + 10].xyzw, r1.xyzw);
      r12.y = dot(cb2[asint(r8.w) + 11].xyzw, r1.xyzw);
      r12.z = dot(cb2[asint(r8.w) + 12].xyzw, r1.xyzw);
      r13.xyz = asfloat(-(int3)(r12.xyz >= (float3)(0.0)));
      r13.xyz = asfloat(asuint(r13.xyz) & (uint3)(0x3f800000u));
      r14.x = -cb2[asint(r8.w) + 13].x + cb2[asint(r8.w) + 13].w;
      r14.yz = -cb2[asint(r8.w) + 13].yz + cb2[asint(r8.w) + 14].xy;
      r13.xyz = r14.xyz * r13.xyz + cb2[asint(r8.w) + 13].xyz;
      r14.xyz = -abs(r12.xyz) + (float3)(1.0);
      r9.xyz = r13.xyz * r14.xyz;
      r9.xy = min(r9.zw, r9.xy);
      r6.x = min(r9.y, r9.x);
      r9.x = asfloat(-(int)(0.0 >= r6.x));
      [branch] if (asuint(r9.x) != 0u) {
        r14.y = asfloat(asint(r11.x) + 1);
        r14.x = r11.y;
        r11.xy = r14.yx;
        continue;
      }
      r9.x = asfloat(-(int)(asint(cb2[asint(r8.w) + 14].w) == 1));
      [branch] if (asuint(r9.x) != 0u) {
        r9.x = dot(abs(r12.xyz), abs(r12.xyz));
        r9.z = asfloat(-(int)(r9.x >= 1.0));
        [branch] if (asuint(r9.z) != 0u) {
          r14.y = asfloat(asint(r11.x) + 1);
          r14.x = r11.y;
          r11.xy = r14.yx;
          continue;
        }
        r9.x = sqrt(r9.x);
        r14.xyz = abs(r12.xyz) / r9.xxx;
        r15.xyz = (float3)(1.0) / r13.xyz;
        r9.z = dot(r15.xyz, r14.xyz);
        r9.x = -r9.x + 1.0;
        r6.x = saturate(r9.x / r9.z);
      } else {
        r9.x = asfloat(-(int)(asint(cb2[asint(r8.w) + 14].w) == 3));
        [branch] if (asuint(r9.x) != 0u) {
          r9.x = dot(abs(r12.xz), abs(r12.xz));
          r9.z = asfloat(-(int)(r9.x >= 1.0));
          [branch] if (asuint(r9.z) != 0u) {
            r14.y = asfloat(asint(r11.x) + 1);
            r14.x = r11.y;
            r11.xy = r14.yx;
            continue;
          }
          r9.x = sqrt(r9.x);
          r11.zw = abs(r12.xz) / r9.xx;
          r12.xy = (float2)(1.0) / r13.xz;
          r9.z = dot(r12.xy, r11.zw);
          r9.x = -r9.x + 1.0;
          r9.x = r9.x / r9.z;
          r6.x = min(r9.y, r9.x);
        }
      }
    } else {
      r6.x = 1.0;
    }
    r9.x = 1.0 + -cb2[asint(r8.w) + 9].z;
    r9.x = r9.x * cb2[asint(r8.w) + 8].w;
    r9.x = asfloat(-(int)(r9.x < 0.5));
    r9.y = -r2.w * cb2[asint(r8.w) + 15].x + 1.0;
    r10.z = r6.x * r9.y;
    r10.y = cb2[asint(r8.w) + 15].x * r5.w + r6.z;
    r9.xyz = (asuint(r9.xxx) != (uint3)0) ? r10.xyz : r6.yzx;
    r6.x = asfloat(-(int)(0.0 >= r9.z));
    [branch] if (asuint(r6.x) != 0u) {
      r12.y = asfloat(asint(r11.x) + 1);
      r12.x = r11.y;
      r11.xy = r12.yx;
      continue;
    }
    r6.x = asfloat(asint(r11.y) << (2u & 31u));
    x0[asint(r6.x)].x = r11.x;
    x0[asint(r6.x) + 1].x = r9.z;
    x0[asint(r6.x) + 2].x = r9.x;
    x0[asint(r6.x) + 3].x = r9.y;
    r11.y = asfloat(asint(r11.y) + 1);
    r6.x = asfloat(-(int)(asuint(r11.y) >= 3u));
    r8.w = asfloat(-(int)(r9.z >= 1.0));
    r6.x = asfloat(asuint(r6.x) | asuint(r8.w));
    [branch] if (asuint(r6.x) != 0u) {
      break;
    }
    r11.x = asfloat(asint(r11.x) + 1);
  }
  r0.z = x0[0].x;
  r1.x = x0[4].x;
  r1.y = x0[8].x;
  r9.x = x0[1].x;
  r1.w = x0[5].x;
  r2.w = r6.z * g_BGAmbientParameter.w;
  r2.w = min(r2.w, 1.0);
  r5.w = x0[3].x;
  r6.x = x0[7].x;
  r6.y = x0[11].x;
  r2.w = -r2.w + 1.0;
  r10.x = x0[2].x;
  r10.y = x0[6].x;
  r10.z = x0[10].x;
  r10.xyz = -r2.www * r10.yxz + (float3)(1.0);
  r2.w = -r9.x + 1.0;
  r9.y = r1.w * r2.w;
  r9.z = -r1.w * r2.w + r2.w;
  r0.z = asfloat(asint(r0.z) * 12);
  r1.xy = asfloat(asint(r1.xy) * (int2)(12));
  r11.x = cb2[asint(r0.z) + 15].y;
  r11.y = cb2[asint(r1.x) + 15].y;
  r11.z = cb2[asint(r1.y) + 15].y;
  r2.w = dot(r11.xyz, r9.xyz);
  r2.w = r2.w * r6.w;
  r6.zw = g_SamplerOcclusion_T.Sample(g_SamplerOcclusion_S_s, r0.xy).xw;
  r6.w = -r6.w + 1.0;
  r6.z = r6.z * r6.z + -1.0;
  r2.w = r2.w * r6.z + 1.0;
  r2.w = min(r6.w, r2.w);
  r4.xzw = r4.xzw * r6.www;
  r9.yzw = g_SamplerLightDiffuse_T.Sample(g_SamplerLightDiffuse_S_s, r0.xy).xyz;
  r9.yzw = r6.www * r9.yzw;
  r11.xyz = g_SamplerLightSpecular_T.Sample(g_SamplerLightSpecular_S_s, r0.xy).xyz;
  r0.x = cb2[asint(r0.z) + 8].x * r1.z + cb2[asint(r0.z) + 8].y;
  r0.x = r0.x * abs(r0.x);
  r0.x = max(r0.x, cb2[asint(r0.z) + 8].z);
  r0.x = min(r0.x, 1.0);
  r3.w = 1.0;
  r12.x = saturate(dot(r3.xyzw, cb2[asint(r0.z) + 4].xyzw));
  r12.y = saturate(dot(r3.xyzw, cb2[asint(r0.z) + 5].xyzw));
  r12.z = saturate(dot(r3.xyzw, cb2[asint(r0.z) + 6].xyzw));
  r12.xyz = r12.xyz * cb2[asint(r0.z) + 7].www;
  r12.xyz = r0.xxx * r12.xyz;
  r13.xyz = r5.www * r12.xyz;
  r0.x = asfloat(-(int)(r9.x < 1.0));
  [branch] if (asuint(r0.x) != 0u) {
    r0.y = cb2[asint(r1.x) + 8].x * r1.z + cb2[asint(r1.x) + 8].y;
    r0.y = r0.y * abs(r0.y);
    r0.y = max(r0.y, cb2[asint(r1.x) + 8].z);
    r0.y = min(r0.y, 1.0);
    r14.x = saturate(dot(r3.xyzw, cb2[asint(r1.x) + 4].xyzw));
    r14.y = saturate(dot(r3.xyzw, cb2[asint(r1.x) + 5].xyzw));
    r14.z = saturate(dot(r3.xyzw, cb2[asint(r1.x) + 6].xyzw));
    r14.xyz = r14.xyz * cb2[asint(r1.x) + 7].www;
    r14.xyz = r0.yyy * r14.xyz;
    r15.xyz = r6.xxx * r14.xyz;
    r0.y = asfloat(-(int)(r1.w < 1.0));
    [branch] if (asuint(r0.y) != 0u) {
      r0.y = cb2[asint(r1.y) + 8].x * r1.z + cb2[asint(r1.y) + 8].y;
      r0.y = r0.y * abs(r0.y);
      r0.y = max(r0.y, cb2[asint(r1.y) + 8].z);
      r0.y = min(r0.y, 1.0);
      r16.x = saturate(dot(r3.xyzw, cb2[asint(r1.y) + 4].xyzw));
      r16.y = saturate(dot(r3.xyzw, cb2[asint(r1.y) + 5].xyzw));
      r16.z = saturate(dot(r3.xyzw, cb2[asint(r1.y) + 6].xyzw));
      r16.xyz = r16.xyz * cb2[asint(r1.y) + 7].www;
      r16.xyz = r0.yyy * r16.xyz;
      r16.xyz = r6.yyy * r16.xyz;
      r14.xyz = r14.xyz * r6.xxx + -r16.xyz;
      r15.xyz = r1.www * r14.xyz + r16.xyz;
      r0.y = -r10.z + r10.x;
      r10.x = r1.w * r0.y + r10.z;
    }
    r12.xyz = r12.xyz * r5.www + -r15.xyz;
    r13.xyz = r9.xxx * r12.xyz + r15.xyz;
    r0.y = -r10.x + r10.y;
    r10.y = r9.x * r0.y + r10.x;
  }
  r10.xzw = r13.xyz + -g_BGAmbientParameter.xyz;
  r10.xyz = r10.yyy * r10.xzw + g_BGAmbientParameter.xyz;
  r0.y = dot(-r2.xyz, r3.xyz);
  r0.y = r0.y + r0.y;
  r3.xyz = r3.xyz * -r0.yyy + -r2.xyz;
  r0.y = -r0.w + 1.0;
  r0.w = -r0.y * r0.y + 1.0;
  r0.w = r0.w * 6.0;
  r3.w = 1.0;
  r2.x = saturate(dot(r3.xyzw, cb2[asint(r0.z) + 4].xyzw));
  r2.y = saturate(dot(r3.xyzw, cb2[asint(r0.z) + 5].xyzw));
  r2.z = saturate(dot(r3.xyzw, cb2[asint(r0.z) + 6].xyzw));
  r12.xyz = r2.xyz * cb2[asint(r0.z) + 7].www;
  r13.x = saturate(dot(r3.xyzw, cb2[1].xyzw));
  r13.y = saturate(dot(r3.xyzw, cb2[2].xyzw));
  r13.z = saturate(dot(r3.xyzw, cb2[3].xyzw));
  r13.xyz = r13.xyz * cb2[0].yyy;
  r1.z = dot(r12.xyz, float3(0.298909992, 0.586610019, 0.114480004));
  r6.z = dot(r13.xyz, float3(0.298909992, 0.586610019, 0.114480004));
  r1.z = r1.z + 0.00100000005;
  r1.z = r6.z / r1.z;
  r1.z = min(r1.z, 0.5);
  r2.xyz = cb2[asint(r0.z) + 7].www * r2.xyz + -r13.xyz;
  r2.xyz = r1.zzz * r2.xyz + r13.xyz;
  r14.x = dot(g_CameraParameter.m_InverseViewMatrix._m00_m01_m02, r3.xyz);
  r14.y = dot(g_CameraParameter.m_InverseViewMatrix._m10_m11_m12, r3.xyz);
  r14.z = dot(g_CameraParameter.m_InverseViewMatrix._m20_m21_m22, r3.xyz);
  r1.z = dot(r14.xyz, r14.xyz);
  r1.z = rsqrt(r1.z);
  r14.xyz = r1.zzz * r14.xyz;
  r14.w = 0.100000001 + cb2[asint(r0.z) + 9].w;
  r15.xyzw = g_SamplerReflectionArray_T.SampleLevel(g_SamplerReflectionArray_S_s, r14.xyzw, r0.w).xyzw;
  r15.xyz = r15.xyz * r15.xyz;
  r1.z = r15.w + 9.99999975e-05;
  r15.xyz = r15.xyz / r1.zzz;
  r15.xyz = r15.xyz * cb2[asint(r0.z) + 9].xxx + cb2[asint(r0.z) + 9].yyy;
  r12.xyz = r12.xyz * r15.xyz + -r2.xyz;
  r12.xyz = r15.www * r12.xyz + r2.xyz;
  r12.xyz = r5.www * r12.xyz;
  r15.xyz = -r2.xyz + r15.xyz;
  r2.xyz = r15.www * r15.xyz + r2.xyz;
  r15.xyz = r12.xyz * (float3)(2.3561945);
  r2.xyz = -r12.xyz * (float3)(2.3561945) + r2.xyz;
  r2.xyz = cb2[asint(r0.z) + 9].zzz * r2.xyz + r15.xyz;
  [branch] if (asuint(r0.x) != 0u) {
    r12.x = saturate(dot(r3.xyzw, cb2[asint(r1.x) + 4].xyzw));
    r12.y = saturate(dot(r3.xyzw, cb2[asint(r1.x) + 5].xyzw));
    r12.z = saturate(dot(r3.xyzw, cb2[asint(r1.x) + 6].xyzw));
    r15.xyz = r12.xyz * cb2[asint(r1.x) + 7].www;
    r0.x = dot(r15.xyz, float3(0.298909992, 0.586610019, 0.114480004));
    r0.x = r0.x + 0.00100000005;
    r0.x = r6.z / r0.x;
    r0.x = min(r0.x, 0.5);
    r12.xyz = cb2[asint(r1.x) + 7].www * r12.xyz + -r13.xyz;
    r12.xyz = r0.xxx * r12.xyz + r13.xyz;
    r14.w = 0.100000001 + cb2[asint(r1.x) + 9].w;
    r16.xyzw = g_SamplerReflectionArray_T.SampleLevel(g_SamplerReflectionArray_S_s, r14.xyzw, r0.w).xyzw;
    r16.xyz = r16.xyz * r16.xyz;
    r0.x = r16.w + 9.99999975e-05;
    r16.xyz = r16.xyz / r0.xxx;
    r16.xyz = r16.xyz * cb2[asint(r1.x) + 9].xxx + cb2[asint(r1.x) + 9].yyy;
    r15.xyz = r15.xyz * r16.xyz + -r12.xyz;
    r15.xyz = r16.www * r15.xyz + r12.xyz;
    r15.xyz = r6.xxx * r15.xyz;
    r16.xyz = -r12.xyz + r16.xyz;
    r12.xyz = r16.www * r16.xyz + r12.xyz;
    r16.xyz = r15.xyz * (float3)(2.3561945);
    r12.xyz = -r15.xyz * (float3)(2.3561945) + r12.xyz;
    r12.xyz = cb2[asint(r1.x) + 9].zzz * r12.xyz + r16.xyz;
    r0.x = asfloat(-(int)(r1.w < 1.0));
    [branch] if (asuint(r0.x) != 0u) {
      r15.x = saturate(dot(r3.xyzw, cb2[asint(r1.y) + 4].xyzw));
      r15.y = saturate(dot(r3.xyzw, cb2[asint(r1.y) + 5].xyzw));
      r15.z = saturate(dot(r3.xyzw, cb2[asint(r1.y) + 6].xyzw));
      r3.xyz = r15.xyz * cb2[asint(r1.y) + 7].www;
      r0.x = dot(r3.xyz, float3(0.298909992, 0.586610019, 0.114480004));
      r0.x = r0.x + 0.00100000005;
      r0.x = r6.z / r0.x;
      r0.x = min(r0.x, 0.5);
      r6.xzw = cb2[asint(r1.y) + 7].www * r15.xyz + -r13.xyz;
      r6.xzw = r0.xxx * r6.xzw + r13.xyz;
      r14.w = 0.100000001 + cb2[asint(r1.y) + 9].w;
      r13.xyzw = g_SamplerReflectionArray_T.SampleLevel(g_SamplerReflectionArray_S_s, r14.xyzw, r0.w).xyzw;
      r0.xzw = r13.xyz * r13.xyz;
      r1.x = r13.w + 9.99999975e-05;
      r0.xzw = r0.xzw / r1.xxx;
      r0.xzw = r0.xzw * cb2[asint(r1.y) + 9].xxx + cb2[asint(r1.y) + 9].yyy;
      r3.xyz = r3.xyz * r0.xzw + -r6.xzw;
      r3.xyz = r13.www * r3.xyz + r6.xzw;
      r3.xyz = r6.yyy * r3.xyz;
      r0.xzw = -r6.xzw + r0.xzw;
      r0.xzw = r13.www * r0.xzw + r6.xzw;
      r6.xyz = r3.xyz * (float3)(2.3561945);
      r0.xzw = -r3.xyz * (float3)(2.3561945) + r0.xzw;
      r0.xzw = cb2[asint(r1.y) + 9].zzz * r0.xzw + r6.xyz;
      r1.xyz = -r0.xzw + r12.xyz;
      r12.xyz = r1.www * r1.xyz + r0.xzw;
    }
    r0.xzw = r2.xyz + -r12.xyz;
    r2.xyz = r9.xxx * r0.xzw + r12.xyz;
  }
  r0.xyz = max(r5.xyz, r0.yyy);
  r0.xyz = -r5.xyz + r0.xyz;
  r0.w = -abs(r4.y) + 1.0;
  r1.x = r0.w * r0.w;
  r1.x = r1.x * r1.x;
  r0.w = r0.w * r1.x;
  r0.xyz = r0.xyz * r0.www + r5.xyz;
  r0.xyz = r0.xyz * r2.xyz;
  r1.xyz = r9.yzw * (float3)(0.333333343);
  r0.w = dot(r1.xyz, (float3)(1.0));
  r0.w = saturate(r0.w * 3.0);
  r0.w = r0.w * 0.649999976 + 0.349999994;
  r0.xyz = r0.www * r0.xyz;
  r1.xyz = r10.xyz * r2.www + r9.yzw;
  r0.xyz = r0.xyz * r2.www + r11.xyz;
  r0.xyz = r4.xzw * r0.xyz;
  r1.xyz = r8.xyz * r1.xyz + r0.xyz;
  r1.xyz = r7.xyz + r1.xyz;
  r2.xyz = r7.www * r7.xyz;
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
  r0.xyz = sqrt(r0.xyz);
  o0.xyz = r0.xyz * g_CommonParameter.m_Misc2.xxx;
  o0.w = r0.w;
  return;
}
