// Background composite (deferred world: terrain, buildings, not the characters), drawn twice per
// frame into the scene target: albedo * (light diffuse + SH ambient * AO) + specular, with the
// ambient probes (g_AmbientParamArray, up to 64, three blended per pixel) and their cubemap
// reflections (g_SamplerReflectionArray), written as sqrt(color) * m_Misc2.x.
// Translated from the Dec 2026 dump's disassembly with scripts/asm_to_hlsl.py (3Dmigoto breaks its
// dynamically indexed cbuffer loop); the probe selection and the material index rewritten by hand
// with int variables (see there). Changes to the game's result: screen space reflections replace
// the cubemap reflection where their rays hit (ssr_sample.hlsli, ssr.hpp), multi-bounce AO
// (Jimenez et al. 2016) colors and lifts the diffuse SH ambient occlusion from the surface albedo,
// and full-res bent normals (ao_full.hpp, t23) optionally steer the diffuse ambient SH and compute
// cone-based specular occlusion on the cubemap IBL. Replaced while SSR, Multi-Bounce AO, Bent
// Normals, Specular Occlusion or the A/B setting "Replace Composite (Debug)" is on (addon.cpp).

#include "./ssr_sample.hlsli"

// Cosine-weighted spherical cap overlap area (divided by pi) of two cones with half-angles r1, r2
// separated by angle d, C1-smooth between the containment (d = |r1 - r2|) and disjoint (d = r1 + r2)
// boundaries. Used twice for specular occlusion: occluded cone vs. unoccluded hemisphere.
float CosineCapOverlap(float r1, float r2, float d) {
  if (d >= r1 + r2) return 0.f;
  const float min_r = min(r1, r2);
  const float s = sin(min_r);
  const float area = s * s;
  if (d <= abs(r1 - r2)) return area;
  const float t = saturate((r1 + r2 - d) / max(2.f * min_r, 1e-4f));
  return area * t * t * (3.f - 2.f * t);
}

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

// Ambient probes (g_AmbientParamArray after its header). fxc reads a dynamically indexed cbuffer
// with a compare/select chain over every row as soon as one read is an integer (12k instructions
// instead of ~600, uint fields read as 0, see HANDOVER.md), so composite.hpp copies them into a
// structured buffer at t20 and the loop reads that one.
struct AmbientProbe
{
  float4 sh[3];            // SH ambient, dotted with the normal
  float4 color;            // .w: SH scale
  float4 atten;            // .xyz: slope, intercept, min of the height attenuation; .w: sky visibility
  float4 reflection;       // .xy: reflection scale, offset; .z: bake light rate; .w: cubemap slice
  float4 inv_matrix[3];    // world -> probe volume
  float4 interp;           // fade distances of the volume faces
  float3 interp2;          // .xy: fade distances (continued)
  uint env_space_type;     // 0: everywhere, 1: ellipsoid, 3: cylinder, else box
  float4 misc;             // .x: sky visibility scale; .y: SSAO mask
};

cbuffer g_AmbientParamArray : register(b2)
{
  uint param_num;
  float sky_sh_recip_scale;
  float2 ambient_header_unused;
  float4 sky_sh[3];
}

StructuredBuffer<AmbientProbe> probes : register(t20);
Texture2D<float4> g_ModBentNormalT : register(t23);  // mod: full res view space bent normal * 0.5 + 0.5, w: open cone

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
  r6.zw = g_SamplerGBuffer3_T.Sample(g_SamplerGBuffer3_S_s, r0.xy).zw;
  r7.xyzw = g_SamplerGBuffer4_T.Sample(g_SamplerGBuffer4_S_s, r0.xy).xyzw;
  r8.xyz = r5.xyz * r5.xyz;
  r7.xyz = r7.xyz * r7.xyz;
  const uint shader_type = (uint)(r3.w * 255.0 + 0.5);  // int variable, see the probe selection
  r9.xyzw = float4(g_ShaderTypeParameter[shader_type].BackScatterPower, g_ShaderTypeParameter[shader_type].SheenRate,
                   g_ShaderTypeParameter[shader_type].SheenTintRate, g_ShaderTypeParameter[shader_type].SheenAperture);
  r0.w = g_ShaderTypeParameter[shader_type].UseSubSurfaceRate;
  r0.z = g_ShaderTypeParameter[shader_type].FurLength;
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
  // Probe selection, up to three probes (slot: probe index; x0[slot * 4 + 1..3]: weight, sky
  // visibility, sky visibility scale term). Probe indices live in int variables here, not in the
  // float registers of the translation (fxc flushes small integers stored as floats to 0).
  const int probe_last = (int)param_num - 1;
  int probe_of_slot[3] = { probe_last, probe_last, probe_last };
  x0[1].x = 1.0;
  x0[3].x = r6.z;
  x0[2].x = 1.0;
  x0[5].x = 1.0;
  x0[6].x = 1.0;
  x0[7].x = r6.z;
  x0[10].x = 1.0;
  x0[11].x = r6.z;
  r2.w = r6.z * r6.z;
  r5.w = -r6.z + 1.0;
  r1.w = 1.0;
  r9.w = 1.0;
  r10.x = asfloat(0x00000000);
  r6.y = 1.0;
  int slot = 0;
  [loop] for (int probe = 0; probe < 64; ++probe) {
    [branch] if ((uint)probe >= (uint)probe_last) break;
    [branch] if (probes[probe].env_space_type != 0u) {
      r12.x = dot(probes[probe].inv_matrix[0].xyzw, r1.xyzw);
      r12.y = dot(probes[probe].inv_matrix[1].xyzw, r1.xyzw);
      r12.z = dot(probes[probe].inv_matrix[2].xyzw, r1.xyzw);
      r13.xyz = asfloat(-(int3)(r12.xyz >= (float3)(0.0)));
      r13.xyz = asfloat(asuint(r13.xyz) & (uint3)(0x3f800000u));
      r14.x = -probes[probe].interp.x + probes[probe].interp.w;
      r14.yz = -probes[probe].interp.yz + probes[probe].interp2.xy;
      r13.xyz = r14.xyz * r13.xyz + probes[probe].interp.xyz;
      r14.xyz = -abs(r12.xyz) + (float3)(1.0);
      r9.xyz = r13.xyz * r14.xyz;
      r9.xy = min(r9.zw, r9.xy);
      r6.x = min(r9.y, r9.x);
      [branch] if (0.0 >= r6.x) continue;
      const uint env_space_type = probes[probe].env_space_type;
      [branch] if (env_space_type == 1u) {
        r9.x = dot(abs(r12.xyz), abs(r12.xyz));
        [branch] if (r9.x >= 1.0) continue;
        r9.x = sqrt(r9.x);
        r14.xyz = abs(r12.xyz) / r9.xxx;
        r15.xyz = (float3)(1.0) / r13.xyz;
        r9.z = dot(r15.xyz, r14.xyz);
        r9.x = -r9.x + 1.0;
        r6.x = saturate(r9.x / r9.z);
      } else {
        [branch] if (env_space_type == 3u) {
          r9.x = dot(abs(r12.xz), abs(r12.xz));
          [branch] if (r9.x >= 1.0) continue;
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
    r9.x = 1.0 + -probes[probe].reflection.z;
    r9.x = r9.x * probes[probe].atten.w;
    const bool low_sky_visibility = r9.x < 0.5;
    r9.y = -r2.w * probes[probe].misc.x + 1.0;
    r10.z = r6.x * r9.y;
    r10.y = probes[probe].misc.x * r5.w + r6.z;
    r9.xyz = low_sky_visibility ? r10.xyz : r6.yzx;
    [branch] if (0.0 >= r9.z) continue;
    probe_of_slot[slot] = probe;
    x0[slot * 4 + 1].x = r9.z;
    x0[slot * 4 + 2].x = r9.x;
    x0[slot * 4 + 3].x = r9.y;
    ++slot;
    [branch] if (slot >= 3 || r9.z >= 1.0) break;
  }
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
  r11.x = probes[probe_of_slot[0]].misc.y;
  r11.y = probes[probe_of_slot[1]].misc.y;
  r11.z = probes[probe_of_slot[2]].misc.y;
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
  r0.x = probes[probe_of_slot[0]].atten.x * r1.z + probes[probe_of_slot[0]].atten.y;
  r0.x = r0.x * abs(r0.x);
  r0.x = max(r0.x, probes[probe_of_slot[0]].atten.z);
  r0.x = min(r0.x, 1.0);
  const float3 geom_normal = r3.xyz;
  bool has_bent = false;
  float3 bent_normal = geom_normal;
  float bent_openness = 1.f;
  if (CUSTOM_AO_BENT_NORMALS > 0.f || CUSTOM_AO_SPECULAR_OCCLUSION > 0.f) {
    uint2 bent_size;
    g_ModBentNormalT.GetDimensions(bent_size.x, bent_size.y);
    if (bent_size.x != 0u) {
      const float4 bent_sample = g_ModBentNormalT.Load(int3(min(int2(v0.xy), int2(bent_size) - 1), 0));
      float3 raw_bent = bent_sample.xyz * 2.f - 1.f;
      const float raw_len_sq = dot(raw_bent, raw_bent);
      if (raw_len_sq > 1e-4f) {
        bent_normal = raw_bent * rsqrt(raw_len_sq);
        const float b_dot_n = dot(bent_normal, geom_normal);
        if (b_dot_n < 0.f) {
          bent_normal = normalize(bent_normal - b_dot_n * geom_normal + 1e-3f * geom_normal);
        }
        bent_openness = saturate(bent_sample.w);
        has_bent = true;
      }
    }
  }
  float3 sh_normal = geom_normal;
  if (has_bent && CUSTOM_AO_BENT_NORMALS > 0.f) {
    const float3 mixed = lerp(geom_normal, bent_normal, saturate(CUSTOM_AO_BENT_NORMALS));
    const float mixed_len_sq = dot(mixed, mixed);
    if (mixed_len_sq > 1e-6f) sh_normal = mixed * rsqrt(mixed_len_sq);
  }
  const float4 diffuse_sh_n = float4(sh_normal, 1.0);
  r3.w = 1.0;
  r12.x = saturate(dot(diffuse_sh_n, probes[probe_of_slot[0]].sh[0].xyzw));
  r12.y = saturate(dot(diffuse_sh_n, probes[probe_of_slot[0]].sh[1].xyzw));
  r12.z = saturate(dot(diffuse_sh_n, probes[probe_of_slot[0]].sh[2].xyzw));
  r12.xyz = r12.xyz * probes[probe_of_slot[0]].color.www;
  r12.xyz = r0.xxx * r12.xyz;
  r13.xyz = r5.www * r12.xyz;
  r0.x = asfloat(-(int)(r9.x < 1.0));
  [branch] if (asuint(r0.x) != 0u) {
    r0.y = probes[probe_of_slot[1]].atten.x * r1.z + probes[probe_of_slot[1]].atten.y;
    r0.y = r0.y * abs(r0.y);
    r0.y = max(r0.y, probes[probe_of_slot[1]].atten.z);
    r0.y = min(r0.y, 1.0);
    r14.x = saturate(dot(diffuse_sh_n, probes[probe_of_slot[1]].sh[0].xyzw));
    r14.y = saturate(dot(diffuse_sh_n, probes[probe_of_slot[1]].sh[1].xyzw));
    r14.z = saturate(dot(diffuse_sh_n, probes[probe_of_slot[1]].sh[2].xyzw));
    r14.xyz = r14.xyz * probes[probe_of_slot[1]].color.www;
    r14.xyz = r0.yyy * r14.xyz;
    r15.xyz = r6.xxx * r14.xyz;
    r0.y = asfloat(-(int)(r1.w < 1.0));
    [branch] if (asuint(r0.y) != 0u) {
      r0.y = probes[probe_of_slot[2]].atten.x * r1.z + probes[probe_of_slot[2]].atten.y;
      r0.y = r0.y * abs(r0.y);
      r0.y = max(r0.y, probes[probe_of_slot[2]].atten.z);
      r0.y = min(r0.y, 1.0);
      r16.x = saturate(dot(diffuse_sh_n, probes[probe_of_slot[2]].sh[0].xyzw));
      r16.y = saturate(dot(diffuse_sh_n, probes[probe_of_slot[2]].sh[1].xyzw));
      r16.z = saturate(dot(diffuse_sh_n, probes[probe_of_slot[2]].sh[2].xyzw));
      r16.xyz = r16.xyz * probes[probe_of_slot[2]].color.www;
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
  const float3 refl_dir = normalize(r3.xyz);  // unbent reflection vector for specular occlusion below
  const float surface_roughness = r0.w;  // for rough IBL bending and SSR specular occlusion below
  if (has_bent && CUSTOM_AO_BENT_NORMALS > 0.f) {
    // Bend rough cubemap IBL toward the bent normal (Frostbite / UE5 dominant direction):
    // mirror-smooth surfaces keep exact R, rough lobes pull ambient environment from open space.
    const float3 bent_r = lerp(refl_dir, bent_normal, surface_roughness * surface_roughness * saturate(CUSTOM_AO_BENT_NORMALS));
    const float bent_r_len_sq = dot(bent_r, bent_r);
    if (bent_r_len_sq > 1e-6f) r3.xyz = bent_r * rsqrt(bent_r_len_sq);
  }
  r0.y = -r0.w + 1.0;
  r0.w = -r0.y * r0.y + 1.0;
  r0.w = r0.w * 6.0;
  r3.w = 1.0;
  r2.x = saturate(dot(r3.xyzw, probes[probe_of_slot[0]].sh[0].xyzw));
  r2.y = saturate(dot(r3.xyzw, probes[probe_of_slot[0]].sh[1].xyzw));
  r2.z = saturate(dot(r3.xyzw, probes[probe_of_slot[0]].sh[2].xyzw));
  r12.xyz = r2.xyz * probes[probe_of_slot[0]].color.www;
  r13.x = saturate(dot(r3.xyzw, sky_sh[0].xyzw));
  r13.y = saturate(dot(r3.xyzw, sky_sh[1].xyzw));
  r13.z = saturate(dot(r3.xyzw, sky_sh[2].xyzw));
  r13.xyz = r13.xyz * sky_sh_recip_scale.xxx;
  r1.z = dot(r12.xyz, float3(0.298909992, 0.586610019, 0.114480004));
  r6.z = dot(r13.xyz, float3(0.298909992, 0.586610019, 0.114480004));
  r1.z = r1.z + 0.00100000005;
  r1.z = r6.z / r1.z;
  r1.z = min(r1.z, 0.5);
  r2.xyz = probes[probe_of_slot[0]].color.www * r2.xyz + -r13.xyz;
  r2.xyz = r1.zzz * r2.xyz + r13.xyz;
  r14.x = dot(g_CameraParameter.m_InverseViewMatrix._m00_m01_m02, r3.xyz);
  r14.y = dot(g_CameraParameter.m_InverseViewMatrix._m10_m11_m12, r3.xyz);
  r14.z = dot(g_CameraParameter.m_InverseViewMatrix._m20_m21_m22, r3.xyz);
  r1.z = dot(r14.xyz, r14.xyz);
  r1.z = rsqrt(r1.z);
  r14.xyz = r1.zzz * r14.xyz;
  r14.w = 0.100000001 + probes[probe_of_slot[0]].reflection.w;
  r15.xyzw = g_SamplerReflectionArray_T.SampleLevel(g_SamplerReflectionArray_S_s, r14.xyzw, r0.w).xyzw;
  r15.xyz = r15.xyz * r15.xyz;
  r1.z = r15.w + 9.99999975e-05;
  r15.xyz = r15.xyz / r1.zzz;
  r15.xyz = r15.xyz * probes[probe_of_slot[0]].reflection.xxx + probes[probe_of_slot[0]].reflection.yyy;
  r12.xyz = r12.xyz * r15.xyz + -r2.xyz;
  r12.xyz = r15.www * r12.xyz + r2.xyz;
  r12.xyz = r5.www * r12.xyz;
  r15.xyz = -r2.xyz + r15.xyz;
  r2.xyz = r15.www * r15.xyz + r2.xyz;
  r15.xyz = r12.xyz * (float3)(2.3561945);
  r2.xyz = -r12.xyz * (float3)(2.3561945) + r2.xyz;
  r2.xyz = probes[probe_of_slot[0]].reflection.zzz * r2.xyz + r15.xyz;
  [branch] if (asuint(r0.x) != 0u) {
    r12.x = saturate(dot(r3.xyzw, probes[probe_of_slot[1]].sh[0].xyzw));
    r12.y = saturate(dot(r3.xyzw, probes[probe_of_slot[1]].sh[1].xyzw));
    r12.z = saturate(dot(r3.xyzw, probes[probe_of_slot[1]].sh[2].xyzw));
    r15.xyz = r12.xyz * probes[probe_of_slot[1]].color.www;
    r0.x = dot(r15.xyz, float3(0.298909992, 0.586610019, 0.114480004));
    r0.x = r0.x + 0.00100000005;
    r0.x = r6.z / r0.x;
    r0.x = min(r0.x, 0.5);
    r12.xyz = probes[probe_of_slot[1]].color.www * r12.xyz + -r13.xyz;
    r12.xyz = r0.xxx * r12.xyz + r13.xyz;
    r14.w = 0.100000001 + probes[probe_of_slot[1]].reflection.w;
    r16.xyzw = g_SamplerReflectionArray_T.SampleLevel(g_SamplerReflectionArray_S_s, r14.xyzw, r0.w).xyzw;
    r16.xyz = r16.xyz * r16.xyz;
    r0.x = r16.w + 9.99999975e-05;
    r16.xyz = r16.xyz / r0.xxx;
    r16.xyz = r16.xyz * probes[probe_of_slot[1]].reflection.xxx + probes[probe_of_slot[1]].reflection.yyy;
    r15.xyz = r15.xyz * r16.xyz + -r12.xyz;
    r15.xyz = r16.www * r15.xyz + r12.xyz;
    r15.xyz = r6.xxx * r15.xyz;
    r16.xyz = -r12.xyz + r16.xyz;
    r12.xyz = r16.www * r16.xyz + r12.xyz;
    r16.xyz = r15.xyz * (float3)(2.3561945);
    r12.xyz = -r15.xyz * (float3)(2.3561945) + r12.xyz;
    r12.xyz = probes[probe_of_slot[1]].reflection.zzz * r12.xyz + r16.xyz;
    r0.x = asfloat(-(int)(r1.w < 1.0));
    [branch] if (asuint(r0.x) != 0u) {
      r15.x = saturate(dot(r3.xyzw, probes[probe_of_slot[2]].sh[0].xyzw));
      r15.y = saturate(dot(r3.xyzw, probes[probe_of_slot[2]].sh[1].xyzw));
      r15.z = saturate(dot(r3.xyzw, probes[probe_of_slot[2]].sh[2].xyzw));
      r3.xyz = r15.xyz * probes[probe_of_slot[2]].color.www;
      r0.x = dot(r3.xyz, float3(0.298909992, 0.586610019, 0.114480004));
      r0.x = r0.x + 0.00100000005;
      r0.x = r6.z / r0.x;
      r0.x = min(r0.x, 0.5);
      r6.xzw = probes[probe_of_slot[2]].color.www * r15.xyz + -r13.xyz;
      r6.xzw = r0.xxx * r6.xzw + r13.xyz;
      r14.w = 0.100000001 + probes[probe_of_slot[2]].reflection.w;
      r13.xyzw = g_SamplerReflectionArray_T.SampleLevel(g_SamplerReflectionArray_S_s, r14.xyzw, r0.w).xyzw;
      r0.xzw = r13.xyz * r13.xyz;
      r1.x = r13.w + 9.99999975e-05;
      r0.xzw = r0.xzw / r1.xxx;
      r0.xzw = r0.xzw * probes[probe_of_slot[2]].reflection.xxx + probes[probe_of_slot[2]].reflection.yyy;
      r3.xyz = r3.xyz * r0.xzw + -r6.xzw;
      r3.xyz = r13.www * r3.xyz + r6.xzw;
      r3.xyz = r6.yyy * r3.xyz;
      r0.xzw = -r6.xzw + r0.xzw;
      r0.xzw = r13.www * r0.xzw + r6.xzw;
      r6.xyz = r3.xyz * (float3)(2.3561945);
      r0.xzw = -r3.xyz * (float3)(2.3561945) + r0.xzw;
      r0.xzw = probes[probe_of_slot[2]].reflection.zzz * r0.xzw + r6.xyz;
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
  const float3 fresnel = r0.xyz;
  r0.xyz = r0.xyz * r2.xyz;
  r1.xyz = r9.yzw * (float3)(0.333333343);
  r0.w = dot(r1.xyz, (float3)(1.0));
  r0.w = saturate(r0.w * 3.0);
  r0.w = r0.w * 0.649999976 + 0.349999994;
  r0.xyz = r0.www * r0.xyz;
  // Screen space reflections: where a ray hit, the scene it hit replaces the probe's environment
  // (cubemap and SH blend, r2) and the damping of reflections in unlit places (0.35 + 0.65 *
  // diffuse light) that stands in for the occlusion the cubemap doesn't know. The specular
  // occlusion (r2.w: SSAO squared, sky occlusion) applies to a hit only by roughness: a traced hit
  // already knows what is in the way, a rough lobe still reaches into the occluded directions.
  // Fresnel and the specular color (r4.xzw) still apply.
  float spec_occ = r2.w;
  [branch] if (has_bent && CUSTOM_AO_SPECULAR_OCCLUSION > 0.f) {
    const float ao = saturate(r2.w);
    float bent_so = 1.f;
    if (ao < 1.f) {
      const float theta_b = acos(sqrt(saturate(1.f - ao)));
      // Keep the open cone inside the geometric hemisphere: angle(so_axis, N) <= pi/2 - theta_b,
      // so ao -> 1 continuously drives so_axis -> geom_normal and guarantees bent_so -> 1 at
      // grazing view angles without any discontinuity.
      const float max_tilt = max(0.f, 1.57079633f - theta_b);
      const float cos_nb = clamp(dot(geom_normal, bent_normal), -1.f, 1.f);
      const float tilt = acos(cos_nb);
      float3 so_axis = bent_normal;
      if (tilt > max_tilt && tilt > 1e-4f) {
        const float3 tangent = bent_normal - cos_nb * geom_normal;
        const float tangent_len_sq = dot(tangent, tangent);
        if (tangent_len_sq > 1e-8f) {
          float sin_m, cos_m;
          sincos(max_tilt, sin_m, cos_m);
          so_axis = cos_m * geom_normal + sin_m * (tangent * rsqrt(tangent_len_sq));
        } else {
          so_axis = geom_normal;
        }
      }
      const float theta_r = lerp(0.05f, 1.57079633f, surface_roughness * surface_roughness);
      const float theta_occ = acos(clamp(dot(refl_dir, so_axis), -1.f, 1.f));
      const float theta_unocc = acos(clamp(dot(refl_dir, geom_normal), -1.f, 1.f));
      const float occ_area = CosineCapOverlap(theta_r, theta_b, theta_occ);
      const float unocc_area = CosineCapOverlap(theta_r, 1.57079633f, theta_unocc);
      bent_so = (unocc_area > 1e-5f ? saturate(occ_area / unocc_area) : ao);
    }
    // When the geometric cone is closed (bent_openness -> 0, e.g. CORTAO rayBits == 0xFFFF),
    // blend cone boosting back to scalar ao so the intentional 0.03 AO floor cannot amplify
    // mirror-smooth IBL.
    bent_so = lerp(ao, bent_so, smoothstep(0.f, 0.08f, bent_openness));
    spec_occ = lerp(spec_occ, bent_so, saturate(CUSTOM_AO_SPECULAR_OCCLUSION));
  }
  const float4 ssr = SsrSample(int2(v0.xy));
  const float ssr_occlusion = lerp(1.0, r2.w, surface_roughness);
  r0.xyz = lerp(r0.xyz * spec_occ, fresnel * ssr.rgb * ssr_occlusion, ssr.a * CUSTOM_SSR_STRENGTH);
  // Multi-bounce ambient occlusion (Jimenez et al. 2016, Practical Realtime Strategies for
  // Accurate Indirect Occlusion): colored diffuse occlusion from the surface albedo (r8).
  // Specular IBL occlusion above keeps scalar r2.w; max(ao, ...) avoids the cubic fit's slight
  // dip below single-bounce AO on very dark surfaces and keeps ao = 1 exact.
  float3 diffuse_ao = r2.www;
  [branch] if (CUSTOM_AO_MULTI_BOUNCE > 0.f) {
    const float ao = saturate(r2.w);
    const float3 albedo = saturate(r8.xyz);
    const float3 a = 2.0404f * albedo - 0.3324f;
    const float3 b = -4.7951f * albedo + 0.6417f;
    const float3 c = 2.7552f * albedo + 0.6903f;
    const float3 multi_bounce = saturate(max(ao, ao * (c + ao * (b + ao * a))));
    diffuse_ao = lerp(diffuse_ao, multi_bounce, CUSTOM_AO_MULTI_BOUNCE);
  }
  r1.xyz = r10.xyz * diffuse_ao + r9.yzw;
  r0.xyz = r0.xyz + r11.xyz;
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
  if (CUSTOM_SSR != 0.f && CUSTOM_SSR_DEBUG != 0.f) r0.xyz = ssr.rgb * ssr.a;
  r0.xyz = sqrt(r0.xyz);
  o0.xyz = r0.xyz * g_CommonParameter.m_Misc2.xxx;
  o0.w = r0.w;
  return;
}
