// Rain puddles: takes last frame's height map of the sky occlusion into the cover map (puddles_common).
// The height map is built anew each frame from the sun cascades, which follow the view: at the edges of
// roofs a cell sees the roof in one frame and the ground in the next. So the cover map's heights rise
// quickly and sink slowly: a roof seen now and then stays, things passing by leave little behind.
#include "../ao/sky_occlusion_common.hlsli"
#include "./puddles_common.hlsli"

Buffer<float4> g_SkyData : register(t20);
Texture2D<uint> g_NearMapT : register(t21);
RWTexture2D<float> u_cover_height : register(u0);
RWTexture2D<uint> u_cover_tile : register(u1);

static const float RISE = 2.f;    // meters per second
static const float SINK = 0.25f;

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  const uint encoded = g_NearMapT.Load(int3(vThreadID.xy, COVER_MIP));
  if (encoded == 0u) return;  // not seen by any cascade: keeps what it has

  const float4 map = g_SkyData[SKY_DATA_NEAR_MAP];
  const float4 params = g_SkyData[SKY_DATA_PARAMS];  // x range, yzw the camera the map is centered on
  const float height = params.z + (DecodeSkyHeight(encoded) - 0.5f) * params.x;
  const float2 corner = params.yw + float2(map.x, -map.y) - map.z;  // on whole cells (sky_occlusion_build)
  const int2 cell = int2(round(corner / COVER_CELL)) + int2(vThreadID.xy);
  const int2 texel = WorldMapTexel(cell);
  const uint tile = CoverTile(cell);
  if (u_cover_tile[texel] != tile) {
    u_cover_tile[texel] = tile;
    u_cover_height[texel] = height;
    return;
  }
  const float seconds = min(CUSTOM_FRAME_TIME_MS * 0.001f, 0.1f);
  const float previous = u_cover_height[texel];
  u_cover_height[texel] = clamp(height, previous - SINK * seconds, previous + RISE * seconds);
}
