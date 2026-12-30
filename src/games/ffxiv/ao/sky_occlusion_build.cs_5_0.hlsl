// Sky occlusion: the matrices and map placement for the scatter and sky passes (sky_occlusion.hpp).
// Dispatched behind the game's AO main pass, whose camera constants (main view) are at b0.
// t21 holds the camera constants of each sun cascade, copied at its first draw (the game's
// g_CameraParameter, 64 registers per cascade).
//
// Every camera constant buffer holds the main camera's view matrices (the casters' wind code goes
// main view -> world -> main view with them), so m_InverseViewMatrix is main view -> world.
// FFXIV's world is y up. Sky space is relative to the camera, which keeps the numbers small.
#include "./sky_occlusion_common.hlsli"

cbuffer g_CameraParameter : register(b0) {
  float4 g_camera[59] : packoffset(c0);  // c3-c5 m_InverseViewMatrix (row major 3x4)
}

Buffer<float4> g_CascadeCameras : register(t21);
RWBuffer<float4> u_sky_data : register(u0);

static const uint CASCADE_REGISTERS = 64u;
static const uint MAIN_VIEW_TO_PROJECTION = 22u;  // c22-c25

// Map center in sky space, snapped to whole texels of mip 2: casters land on the same texels up to
// there while the camera moves (puddles_cover needs mip 2 of the near map fixed in the world).
float4 PlaceMap(float3 camera, float half_extent) {
  const float texel = 4.f * 2.f * half_extent / SKY_HEIGHT_MAP_SIZE;
  const float2 center = floor(camera.xz / texel + 0.5f) * texel - camera.xz;
  return float4(center.x, -center.y, half_extent, 0.f);
}

[numthreads(8, 1, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  const uint cascade = vThreadID.x;

  const float4 inverse_view_x = g_camera[3];
  const float4 inverse_view_y = g_camera[4];
  const float4 inverse_view_z = g_camera[5];
  const float range = 2.f * SkyHeightHalfRange();

  // Main view -> sky space: x = x - cam.x, y = -(z - cam.z), z = (top - y) / range with the top
  // SkyHeightHalfRange() above the camera.
  const float4x4 main_view_to_sky = float4x4(
      float4(inverse_view_x.xyz, 0.f),
      -float4(inverse_view_z.xyz, 0.f),
      float4(-inverse_view_y.xyz, SkyHeightHalfRange()) / range,
      float4(0.f, 0.f, 0.f, 1.f));

  if (cascade == 0u) {
    [unroll] for (uint row = 0u; row < 4u; ++row) {
      u_sky_data[SKY_DATA_MAIN_VIEW + row] = main_view_to_sky[row];
    }
    const float3 camera = float3(inverse_view_x.w, inverse_view_y.w, inverse_view_z.w);
    u_sky_data[SKY_DATA_NEAR_MAP] = PlaceMap(camera, SKY_NEAR_HALF_EXTENT);
    u_sky_data[SKY_DATA_FAR_MAP] = PlaceMap(camera, SkyFarHalfExtent());
    u_sky_data[SKY_DATA_PARAMS] = float4(range, camera);
  }

  // Cascade clip -> main view: the inverse of the cascade's m_MainViewToProjectionMatrix, an
  // orthographic (affine) projection, so the inverse is the inverse 3x3 plus the translation.
  const uint base = cascade * CASCADE_REGISTERS + MAIN_VIEW_TO_PROJECTION;
  const float4 row_x = g_CascadeCameras[base];
  const float4 row_y = g_CascadeCameras[base + 1u];
  const float4 row_z = g_CascadeCameras[base + 2u];
  const float3 cross_yz = cross(row_y.xyz, row_z.xyz);
  const float determinant = dot(row_x.xyz, cross_yz);
  float4x4 cascade_to_sky = (float4x4)0;
  if (abs(determinant) > 1e-20f) {
    const float3x3 inverse = transpose(float3x3(cross_yz, cross(row_z.xyz, row_x.xyz),
                                                cross(row_x.xyz, row_y.xyz)))
                             / determinant;
    const float3 translation = -mul(inverse, float3(row_x.w, row_y.w, row_z.w));
    const float4x4 clip_to_main_view = float4x4(
        float4(inverse[0], translation.x),
        float4(inverse[1], translation.y),
        float4(inverse[2], translation.z),
        float4(0.f, 0.f, 0.f, 1.f));
    cascade_to_sky = mul(main_view_to_sky, clip_to_main_view);
  }
  [unroll] for (uint row = 0u; row < 4u; ++row) {
    u_sky_data[SKY_DATA_CASCADES + cascade * 4u + row] = cascade_to_sky[row];
  }
}
