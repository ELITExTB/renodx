// Largest radius in front of (x) and behind (y) the focus per tile.
#include "./dof_common.hlsli"

Texture2D<float4> t_color : register(t20);  // dof_prefilter
RWTexture2D<float2> u_output : register(u0);

[numthreads(8, 8, 1)]
void main(uint2 tile : SV_DispatchThreadID) {
  const uint2 last = (DOF_SIZE + 1u) / 2u - 1u;
  float2 radius = 0.f;
  for (uint y = 0u; y < DOF_TILE; ++y) {
    for (uint x = 0u; x < DOF_TILE; ++x) {
      const float coc = t_color.Load(uint3(min(tile * DOF_TILE + uint2(x, y), last), 0u)).a;
      radius = max(radius, float2(-coc, coc));
    }
  }
  u_output[tile] = radius;
}
