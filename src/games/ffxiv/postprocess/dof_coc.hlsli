// The game's blur strength in the alpha of its color input to a signed radius (dof_common.hlsli).
// DOF_PHOTO: the group pose's chain (signed, with the strengths of its composite in DOF_PHOTO_SLOT), else the
// cutscenes' (0.5 is sharp, 0 closest, 1 farthest).
#include "./dof_common.hlsli"

#ifdef DOF_PHOTO
cbuffer cWeightSamplingParam : register(b2) {
  float4 cocParam;
  float projToView43;
  float projToView34;
  float nearBlurRate;
  float farBlurRate;
}
#endif

float DofCoc(float strength) {
#ifdef DOF_PHOTO
  const float2 near_far = float2(-strength * nearBlurRate, strength * farBlurRate);
#else
  const float2 near_far = float2(1.f - 2.f * strength, 2.f * strength - 1.f);
#endif
  const float2 radius = saturate(near_far) * float2(DOF_NEAR_RADIUS, DOF_FAR_RADIUS);
  return radius.y - radius.x;
}
