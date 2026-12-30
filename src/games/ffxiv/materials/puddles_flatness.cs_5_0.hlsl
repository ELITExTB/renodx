// Rain puddles: how level the ground is, in a map fixed in the world (puddles_common), from the ground map
// puddles_measure left. Measured around each pixel on screen, it would depend on the view and on the
// characters standing in front of the ground. It follows slowly: whatever comes into view, the puddles fade
// and don't jump.
#include "../shared.h"
#include "./puddles_common.hlsli"
#include "./puddles_surface.hlsli"

RWTexture2D<uint> u_ground : register(u0);  // only read
RWTexture2D<uint> u_flatness : register(u1);

static const float FADE = 0.5f;  // per second

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  const float3 camera = float3(g_camera[3].w, g_camera[4].w, g_camera[5].w);
  const int2 texel = int2(vThreadID.xy);
  const int2 cell = WorldMapCell(texel, camera.xz, GROUND_CELL);
  const uint tile = GroundTile(cell);

  float known;  // relative to the camera
  if (!DecodeGround(u_ground[texel], tile, camera.y, known)) return;

  // The plane that fits the 5x5 cells around it, by least squares. Sums of 1, x, z, height; xx, zz, xz;
  // height * x, height * z (in cells).
  static const float WEIGHTS[5] = {1.f, 4.f, 6.f, 4.f, 1.f};
  float4 sums = 0.f;
  float3 squares = 0.f;
  float2 heights = 0.f;
  [unroll]
  for (int z = -2; z <= 2; ++z) {
    [unroll]
    for (int x = -2; x <= 2; ++x) {
      const int2 other = cell + int2(x, z);
      float other_height;
      if (!DecodeGround(u_ground[WorldMapTexel(other)], GroundTile(other), camera.y + known, other_height)) continue;
      // Without what isn't this ground: things standing on it, other floors.
      const float weight = WEIGHTS[x + 2] * WEIGHTS[z + 2] / 256.f * saturate(2.5f - 5.f * abs(other_height));
      const float2 offset = float2(x, z);
      sums += weight * float4(1.f, offset, other_height);
      squares += weight * float3(offset * offset, offset.x * offset.y);
      heights += weight * other_height * offset;
    }
  }
  if (sums.x < 0.4f) return;  // not enough around it yet
  // Level as far as nothing is known.
  static const float PRIOR = 0.02f;
  squares += float3(PRIOR, PRIOR, 0.f) - float3(sums.yz * sums.yz, sums.y * sums.z) / sums.x;
  heights -= sums.w * sums.yz / sums.x;
  const float target = SlopeFlatness(float2(squares.y * heights.x - squares.z * heights.y,
                                            squares.x * heights.y - squares.z * heights.x)
                                     / ((squares.x * squares.y - squares.z * squares.z) * GROUND_CELL));

  float flatness;
  const float step = FADE * CUSTOM_PUDDLE_SECONDS;
  u_flatness[texel] = EncodeFlatness(DecodeFlatness(u_flatness[texel], tile, flatness)
                                         ? clamp(target, flatness - step, flatness + step)
                                         : target,
                                     tile);
}
