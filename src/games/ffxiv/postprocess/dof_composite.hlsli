// In place of the game's composite: the discs (dof_gather) over the sharp picture.
#include "./dof_coc.hlsli"

Texture2D<float4> t_color : register(t0);  // the game's, its blur strength in the alpha
Texture2D<float4> t_behind : register(t20);
Texture2D<float4> t_front : register(t21);

float4 main(float4 position : SV_POSITION0) : SV_TARGET0 {
  const float4 color = t_color.Load(int3(position.xy, 0));
  const float coc = DofCoc(color.a);

  const float2 half_position = position.xy * 0.5f - 0.5f;
  const int2 first = (int2)floor(half_position);
  const float2 share = half_position - first;
  const int2 last = int2((DOF_SIZE + 1u) / 2u) - 1;
  float4 behind = 0.f;
  float4 front = 0.f;
  [unroll]
  for (int i = 0; i < 4; ++i) {
    const int2 offset = int2(i & 1, i >> 1);
    const int3 pixel = int3(clamp(first + offset, 0, last), 0);
    const float2 weights = lerp(1.f - share, share, (float2)offset);
    behind += t_behind.Load(pixel) * (weights.x * weights.y);
    front += t_front.Load(pixel) * (weights.x * weights.y);
  }

  float3 result = DofDecode(color.rgb);
  if (behind.a > 0.001f) {
    result = lerp(result, behind.rgb / behind.a, smoothstep(0.5f * DOF_MIN_COC, 1.f + DOF_MIN_COC, abs(coc)));
  }
  // The alpha as the game's.
  return float4(sqrt(result * (1.f - front.a) + front.rgb), 0.f);
}
