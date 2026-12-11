// Fullscreen fog, second variant (Evercold; the game's 7.x 0xDB1A07BF, the depth now clamped to
// cFogParam[5].w like the first variant; not seen in the traces): no sky texture
// and no volume map; the distance fog is a LUT by ray length and a height gradient covers the sky
// with the fog color (opacity 1 there). Hand ported from the disassembly; the mod's part is
// ApplyFogSettings (fog_common.hlsli).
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
SamplerState sLut_s : register(s1);
Texture2D<float4> sDepth : register(t0);
Texture2D<float4> sLut : register(t1);

void main(float4 v0 : SV_POSITION0, float2 v1 : TEXCOORD0, out float4 o0 : SV_TARGET0) {
  float depth = max(sDepth.Sample(sDepth_s, cDynamicViewportResolutionParam[0].xy * saturate(v1.xy)).x, cFogParam[5].w);
  const bool sky = depth <= 0.f;

  float4 clip = float4(v1.xy * float2(2.f, -2.f) + float2(-1.f, 1.f), depth, 1.f);
  float3 world = float3(dot(cC2W._m00_m01_m02_m03, clip), dot(cC2W._m10_m11_m12_m13, clip),
                        dot(cC2W._m20_m21_m22_m23, clip))
                 / dot(cC2W._m30_m31_m32_m33, clip);

  // Height fog: two exponential layers, start distance cExpHeightFogParam[0].x.
  float2 falloff = max(cExpHeightFogParam[0].xy, float2(0.f, 9.99999975e-005f));
  float layer_1 = exp2(0.545968354f * -(falloff.y * (world.y - cExpHeightFogParam[0].w)));
  float layer_2 = exp2(0.545968354f * -(max(cExpHeightFogParam[1].y, 9.99999975e-005f) * (world.y - cExpHeightFogParam[1].w)));
  float density = layer_1 * cExpHeightFogParam[0].z + layer_2 * cExpHeightFogParam[1].z;

  float3 ray = world - cFogParam[4].xyz;
  float ray_length_sq = dot(ray, ray);
  float inv_length = rsqrt(max(ray_length_sq, 0.f));
  float ray_length = inv_length * ray_length_sq;
  float3 direction = ray * inv_length;
  float start_scale = 1.f - falloff.x * inv_length;

  float height_fog = 1.f - max(min(exp2(-density * (start_scale * ray_length)), 1.f), cExpHeightFogParam[1].x);
  float height_opacity = height_fog * cExpHeightFogParam[2].x;
  float scatter = 1.f - min(exp2(-density * max(ray_length * start_scale - cExpHeightFogParam[2].w, 0.f)), 1.f);

  // Sky's Rayleigh like term and sun inscattering (power cExpHeightFogParam[2].z).
  float horizon = direction.y * 1.07500005f - 0.075000003f;
  float air = -horizon * 12740000.f + sqrt(horizon * 12740000.f * (horizon * 12740000.f) + 4.07936008e+011f);
  float cos_sun = dot(-direction, cFogParam[2].xyz);
  float rayleigh = (1.f - exp2(air * -9.99999975e-006f)) * (cos_sun * cos_sun + 1.f);
  float3 base_color = rayleigh * 0.0596831031f + cFogParam[0].xyz;
  float sun = exp2(log2(saturate(dot(direction, cFogParam[2].xyz))) * max(cExpHeightFogParam[2].z, 1.f));
  float3 height_color = max(cFogParam[1].xyz * (sun * cFogParam[1].w * cExpHeightFogParam[2].y) * scatter + base_color, 0.f);

  // Distance fog color: the fog color darkened by a height gradient (cFogParam[7]); the sky takes
  // the gradient at the horizon.
  float gradient = sky ? saturate(cFogParam[7].z * cFogParam[7].x)
                       : saturate((-ray.y * inv_length + cFogParam[7].x) * cFogParam[7].z);
  float3 distance_color = max(cFogParam[0].xyz - gradient * cFogParam[7].w * cFogParam[0].xyz, 0.f);

  float3 color = lerp(distance_color, height_color, saturate(height_opacity));
  float distance_fog = sky ? 1.f : sLut.Sample(sLut_s, float2(saturate((ray_length - cFogParam[6].z) * cFogParam[6].w), 0.5f)).x;

  o0 = ApplyFogSettings(color, max(height_opacity, distance_fog), v0, sky);
}
