// Bloom merge (based on jann-hann's FFXIV bloom work): combines the smaller bloom level
// (sInput, weight .x) with the larger one (sMerge1, weight .y), then a brightness driven
// saturation push (.z). Strength scales the bloom weight once, so it is linear.
// Pyramid mode: both levels are replaced by the mod's bloom pyramid (t20, see bloom.hpp), weighted
// with the game's two weights (and the gain the game's blur gives its narrow level).
#include "../shared.h"

cbuffer cMergeWeight : register(b0) {
  float4 cMergeWeight : packoffset(c0);
}

SamplerState sInputS_s : register(s0);
SamplerState sMerge1S_s : register(s1);
Texture2D<float4> sInputT : register(t0);
Texture2D<float4> sMerge1T : register(t1);
Texture2D<float4> t_bloom_pyramid : register(t20);

void main(
    float4 v0 : SV_POSITION0,
    float2 v1 : TEXCOORD0,
    out float4 o0 : SV_TARGET0) {
  float4 bloom = sInputT.Sample(sInputS_s, v1.xy);
  float4 merge = sMerge1T.Sample(sMerge1S_s, v1.xy);

  // vanilla: cMergeWeight.x * bloom + cMergeWeight.y * merge
  // The addon binds t20 to null until the pyramid is ready: fall back to the game's levels.
  uint2 pyramid_size;
  t_bloom_pyramid.GetDimensions(pyramid_size.x, pyramid_size.y);
  float4 combined;
  if (CUSTOM_BLOOM_MODE != 0.f && pyramid_size.x != 0u) {
    // The game's narrow level runs through 0x5E42F039 twice, its weights sum to 3.03: that level
    // carries 3.03^2 = 9.18x the bright pass. The pyramid is normalized, so it gets that gain here.
    static const float kGameLevelGain = 9.18f;
    combined = ((cMergeWeight.x * kGameLevelGain + cMergeWeight.y) * CUSTOM_BLOOM) * t_bloom_pyramid.SampleLevel(sMerge1S_s, v1.xy, 0);
  } else {
    combined = cMergeWeight.y * merge + (cMergeWeight.x * CUSTOM_BLOOM) * bloom;
  }
  o0.w = combined.w;

  float sum_rgb = combined.r + combined.g + combined.b;
  float strength = saturate(sum_rgb * (cMergeWeight.z * CUSTOM_BLOOM_SATURATION) * (1.f / 3.f));
  float grey = sum_rgb * 0.5f;
  o0.rgb = strength * (combined.rgb - grey) + grey;
}
