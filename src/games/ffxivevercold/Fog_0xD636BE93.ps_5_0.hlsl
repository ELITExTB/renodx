// Fullscreen fog (variant with sky texture and volume map, the common one in the Evercold
// benchmark; the game's 7.x 0x57A9C406 plus a G-buffer 1 mask). Hand ported from the disassembly;
// the mod's part is ApplyFogSettings (fog_common.hlsli).
// Distance fog: LUT by linear depth (x opacity, y sky texture vs fog color); height fog: two
// exponential layers along the view ray plus a sun scattering term; optional volume map darkening.
// New in Evercold: pixels whose G-buffer 1 (alpha, bit 7) marks them get no fog at all.
#include "./fog_common.hlsli"

cbuffer cDynamicViewportResolutionParam : register(b0) {
  float4 cDynamicViewportResolutionParam[2] : packoffset(c0);
}

cbuffer cFogParam : register(b1) {
  float4 cFogParam[8] : packoffset(c0);
}

cbuffer cExpHeightFogParam : register(b2) {
  float4 cExpHeightFogParam[3] : packoffset(c0);
}

cbuffer cC2W : register(b3) {
  row_major float4x4 cC2W : packoffset(c0);
}

SamplerState sDepth_s : register(s0);
SamplerState sSky_s : register(s1);
SamplerState sLut_s : register(s2);
SamplerState sVolumeMap_s : register(s3);
Texture2D<float4> sDepth : register(t0);
Texture2D<float4> sSky : register(t1);
Texture2D<float4> sLut : register(t2);
Texture3D<float4> sVolumeMap : register(t3);
SamplerState g_SamplerGBuffer1_s : register(s4);
Texture2D<float4> g_SamplerGBuffer1 : register(t4);

void main(float4 v0 : SV_POSITION0, float2 v1 : TEXCOORD0, out float4 o0 : SV_TARGET0) {
  float2 uv = cDynamicViewportResolutionParam[0].xy * saturate(v1.xy);
  float depth = sDepth.Sample(sDepth_s, uv).x;
  float linear_depth = 1.f / (cFogParam[5].y * depth + cFogParam[5].x);
  const bool sky = depth <= 0.f;
  const uint material_flags = (uint)(g_SamplerGBuffer1.Sample(g_SamplerGBuffer1_s, uv).w * 255.f + 0.5f);
  if (((material_flags >> 7u) & 1u) != 0u && depth > 0.f) {
    o0 = 0.f;
    return;
  }

  // Distance fog: opacity (x) and sky texture weight (y) from the LUT, none on the sky.
  float2 distance_fog = sLut.Sample(sLut_s, float2(cFogParam[4].w * linear_depth + cFogParam[3].w, 0.5f)).xy;
  distance_fog *= sky ? 0.f : 1.f;
  float3 distance_color = distance_fog.y * (sSky.Sample(sSky_s, uv).xyz - cFogParam[0].xyz) + cFogParam[0].xyz;

  // World position of the pixel, ray from the camera.
  float4 clip = float4(v1.xy * float2(2.f, -2.f) + float2(-1.f, 1.f), max(depth, cFogParam[5].w), 1.f);
  float3 world = float3(dot(cC2W._m00_m01_m02_m03, clip), dot(cC2W._m10_m11_m12_m13, clip),
                        dot(cC2W._m20_m21_m22_m23, clip))
                 / dot(cC2W._m30_m31_m32_m33, clip);
  float3 ray = world - cFogParam[4].xyz;
  float ray_length_sq = dot(ray, ray);
  float inv_length = rsqrt(max(ray_length_sq, 0.f));
  float ray_length = ray_length_sq * inv_length;
  float3 direction = ray * inv_length;

  // Height fog: two exponential layers, start distance cExpHeightFogParam[0].x.
  float2 falloff = max(cExpHeightFogParam[0].xy, float2(0.f, 9.99999975e-005f));
  float start_scale = 1.f - falloff.x * inv_length;
  float layer_1 = exp2(0.545968354f * -(falloff.y * (world.y - cExpHeightFogParam[0].w)));
  float layer_2 = exp2(0.545968354f * -(max(cExpHeightFogParam[1].y, 9.99999975e-005f) * (world.y - cExpHeightFogParam[1].w)));
  float density = layer_1 * cExpHeightFogParam[0].z + layer_2 * cExpHeightFogParam[1].z;
  float height_fog = 1.f - max(min(exp2(-density * ray_length * start_scale), 1.f), cExpHeightFogParam[1].x);
  float scatter_transmittance = min(exp2(-density * max(ray_length * start_scale - cExpHeightFogParam[2].w, 0.f)), 1.f);

  // Sun inscattering (power cExpHeightFogParam[2].z) and the sky's Rayleigh like term.
  float sun = exp2(log2(saturate(dot(direction, cFogParam[2].xyz))) * max(cExpHeightFogParam[2].z, 1.f));
  float3 sun_color = cFogParam[1].xyz * (sun * cFogParam[1].w * cExpHeightFogParam[2].y);
  float horizon = direction.y * 1.07500005f - 0.075000003f;
  float air = -horizon * 12740000.f + sqrt(horizon * 12740000.f * (horizon * 12740000.f) + 4.07936008e+011f);
  float cos_sun = dot(-direction, cFogParam[2].xyz);
  float rayleigh = (1.f - exp2(air * -9.99999975e-006f)) * (cos_sun * cos_sun + 1.f);
  float3 height_color = sun_color * (1.f - scatter_transmittance) + (rayleigh * 0.0596831031f + cFogParam[0].xyz);

  float height_opacity = cExpHeightFogParam[2].x * height_fog;
  float3 color = lerp(max(distance_color, 0.f), max(height_color, 0.f), saturate(height_opacity));

  if (cFogParam[2].w != 1.f) {
    float volume_depth = cFogParam[5].z * max(linear_depth - 0.5f, 0.f);
    float volume = (1.f - sVolumeMap.SampleLevel(sVolumeMap_s, float3(v1.xy, sqrt(volume_depth)), 0).x)
                   / min(max(volume_depth, 1.f), 1.5f);
    float upper = max(cFogParam[2].w, 1.f);
    color *= volume * (min(cFogParam[2].w, 1.f) - upper) + upper;
  }

  o0 = ApplyFogSettings(color, max(distance_fog.x, height_opacity), v0, sky);
}
