// What is in front of the focus blurs over the tiles around it: their radius, where it reaches this one.
#include "./dof_common.hlsli"

Texture2D<float2> t_tiles : register(t20);  // dof_tiles
RWTexture2D<float2> u_output : register(u0);

[numthreads(8, 8, 1)]
void main(uint2 tile : SV_DispatchThreadID) {
  const int2 size = int2(((DOF_SIZE + 1u) / 2u + DOF_TILE - 1u) / DOF_TILE);
  const int reach = (int)ceil(DOF_NEAR_RADIUS / DOF_TILE);
  float2 radius = t_tiles.Load(uint3(tile, 0u));
  for (int y = -reach; y <= reach; ++y) {
    for (int x = -reach; x <= reach; ++x) {
      const int2 neighbor = (int2)tile + int2(x, y);
      if (any(neighbor < 0) || any(neighbor >= size)) continue;
      const float near_radius = t_tiles.Load(int3(neighbor, 0)).x;
      if (near_radius > length(max(abs(float2(x, y)) - 1.f, 0.f)) * DOF_TILE) {
        radius.x = max(radius.x, near_radius);
      }
    }
  }
  u_output[tile] = radius;
}
