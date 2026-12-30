// Color grading: per-channel 1D LUT (256x1, alpha), color filter matrix, dark-scene filter,
// blended with the input by cLutParam.z (7.2+). Input and output are in the intermediate
// (converted by the tone map 0x85E777EF). Not drawn in housing and some other places.
#include "../common.hlsli"
#include "../materials/puddles_debug.hlsli"

cbuffer cFilter : register(b0) {
  row_major float3x4 cFilter : packoffset(c0);
}

cbuffer cFilterForDark : register(b1) {
  row_major float3x4 cFilterForDark : packoffset(c0);
}

cbuffer cLutParam : register(b2) {
  float4 cLutParam : packoffset(c0);
}

cbuffer cDarkFilterParam : register(b3) {
  float4 cDarkFilterParam : packoffset(c0);
}

SamplerState sInputS_s : register(s0);
SamplerState sLutS_s : register(s1);
Texture2D<float4> sInputT : register(t0);
Texture2D<float4> sLutT : register(t1);
Texture2D<float4> sAODebugT : register(t10);  // bound by the addon for the AO / bent normal debug view
Texture2D<float4> sGIDebugT : register(t11);  // bound by the addon for the GI debug view (half res)

// Vanilla grading on an SDR encoded color, identical math to the original shader.
float3 VanillaGrade(float3 input_color, bool fix_black_floor) {
  float4 r0, r1, r3, r4;
  r0.x = 0.5 * cDarkFilterParam.y;
  r0.x = max(0, r0.x);
  r1.w = 0.5;
  r1.xyz = input_color * cLutParam.xxx + cLutParam.yyy;
  r3.x = sLutT.Sample(sLutS_s, r1.xw).w;
  r3.y = sLutT.Sample(sLutS_s, r1.yw).w;
  r3.z = sLutT.Sample(sLutS_s, r1.zw).w;
  r3.w = 1;

  float4 filter_r = cFilter._m00_m01_m02_m03;
  float4 filter_g = cFilter._m10_m11_m12_m13;
  float4 filter_b = cFilter._m20_m21_m22_m23;
  if (fix_black_floor) {
    // RenoDX: the game often lifts blacks a little through the filter offset.
    filter_r.w = filter_r.w > 0.f ? max(0.f, filter_r.w + CUSTOM_BLACK_FLOOR_OFFSET) : filter_r.w;
    filter_g.w = filter_g.w > 0.f ? max(0.f, filter_g.w + CUSTOM_BLACK_FLOOR_OFFSET) : filter_g.w;
    filter_b.w = filter_b.w > 0.f ? max(0.f, filter_b.w + CUSTOM_BLACK_FLOOR_OFFSET) : filter_b.w;
  }
  r1.x = dot(filter_r, r3.xyzw);
  r1.y = dot(filter_g, r3.xyzw);
  r1.z = dot(filter_b, r3.xyzw);

  r0.y = saturate(dot(r1.xyz, float3(0.298909992, 0.586610019, 0.114480004)));
  r0.y = r0.y * 0.899999976 + 0.0500000007;
  r0.z = r0.y + r0.x;
  r0.x = r0.y + -r0.x;
  r0.x = max(0.0500000007, r0.x);
  r0.y = min(0.949999988, r0.z);
  r0.y = r0.y + -r0.x;
  r0.y = 1 / r0.y;
  r0.z = max(0, cDarkFilterParam.x);
  r0.x = r0.z + -r0.x;
  r0.x = saturate(r0.x * r0.y);
  r0.y = r0.x * -2 + 3;
  r0.x = r0.x * r0.x;
  r0.x = r0.y * r0.x;
  r0.x = min(1, r0.x);
  r3.xyz = r1.xyz * cLutParam.xxx + cLutParam.yyy;
  r3.w = 1;
  r4.x = dot(cFilterForDark._m00_m01_m02_m03, r3.xyzw);
  r4.y = dot(cFilterForDark._m10_m11_m12_m13, r3.xyzw);
  r4.z = dot(cFilterForDark._m20_m21_m22_m23, r3.xyzw);
  float3 graded = lerp(r1.xyz, r4.xyz, r0.x);
  return lerp(input_color, graded, cLutParam.z);
}

void main(
    float4 v0 : SV_POSITION0,
    float2 v1 : TEXCOORD0,
    out float4 o0 : SV_TARGET0) {
  float4 r2 = sInputT.Sample(sInputS_s, v1.xy);
  o0.w = r2.w;

  if (CUSTOM_AO_DEBUG != 0.f) {
    uint2 ao_size, screen_size;
    sAODebugT.GetDimensions(ao_size.x, ao_size.y);
    sInputT.GetDimensions(screen_size.x, screen_size.y);
    if (ao_size.x != 0u) {
      int2 ao_pixel = int2(v0.xy * float2(ao_size) / float2(screen_size));
      float4 ao_sample = sAODebugT.Load(int3(ao_pixel, 0));
      float3 debug_rgb = (CUSTOM_AO_DEBUG == 2.f ? saturate(ao_sample.rgb) : saturate(ao_sample.x).xxx);
      o0.xyz = renodx::draw::RenderIntermediatePass(DecodeGame(debug_rgb));
      return;
    }
  }

  if (CUSTOM_GI_DEBUG != 0.f) {
    uint2 gi_size, screen_size;
    sGIDebugT.GetDimensions(gi_size.x, gi_size.y);
    sInputT.GetDimensions(screen_size.x, screen_size.y);
    if (gi_size.x != 0u) {
      // As in the tone map: the zone's grading would tint the bounce light.
      int2 gi_pixel = int2(v0.xy * float2(gi_size) / float2(screen_size));
      float3 gi = max(sGIDebugT.Load(int3(gi_pixel, 0)).rgb, 0.f) * 4.f;
      o0.xyz = renodx::draw::RenderIntermediatePass(gi / (1.f + gi));
      return;
    }
  }

  if (CUSTOM_PUDDLE_DEBUG != 0.f) {
    uint2 screen_size;
    sInputT.GetDimensions(screen_size.x, screen_size.y);
    float3 debug_rgb;
    if (PuddleDebugView(v0.xy, screen_size, debug_rgb)) {
      o0.xyz = renodx::draw::RenderIntermediatePass(DecodeGame(debug_rgb));
      return;
    }
  }

  float3 hdr = renodx::draw::InvertIntermediatePass(max(r2.xyz, 0.f));

  if (RENODX_TONE_MAP_TYPE == TONE_MAP_TYPE_VANILLA) {
    float3 vanilla = VanillaGrade(EncodeGame(saturate(hdr)), false);
    o0.xyz = renodx::draw::RenderIntermediatePass(DecodeGame(vanilla));
    return;
  }

  SdrBridge bridge;
  float3 sdr = BridgeToSdr(hdr, PeakRatio(), bridge);
  float3 graded = DecodeGame(saturate(VanillaGrade(EncodeGame(sdr), true)));
  graded = lerp(sdr, graded, CUSTOM_LUT_STRENGTH);
  float3 restored = BridgeFromSdr(graded, bridge, hdr);
  o0.xyz = renodx::draw::RenderIntermediatePass(restored);
}
