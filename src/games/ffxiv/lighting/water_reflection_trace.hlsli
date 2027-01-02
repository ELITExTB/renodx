// Water screen space reflection trace (the game's 0x5901A900, 64 steps, and 0xC7460E51, 32 steps;
// hand ported from the disassembly). Drawn as the water meshes into a half resolution target (mod: or a full one,
// water_full_resolution.hpp), the water surface shaders read the blurred result (water_reflection_mix: 0x8DBE0BBF) in
// screen space.
// Output contract unchanged: rgb = reflected color * confidence (+ fog along the reflected path),
// a = confidence * step fade.
// Mod changes (marked "mod:"): twice the steps, the step fade only over the last quarter of them
// (vanilla faded every ray past half of its steps, so far hits ended up at low confidence and the
// mix showed only the blur), per pixel jitter from the pixel position instead of the uv, and a
// binary refinement of the hit between the last cell in front and the first behind it. The waves bend
// the rays (Water Waves; vanilla: flat water), with the normals of water_reflections.hpp. Rays that find nothing
// take the sky (Water Sky; vanilla: nothing, the surface shaders show the environment map there). Rain drops leave
// rings (Water Rain Ripples).
#include "../materials/parallax_shadow.hlsli"
#include "../materials/puddles_cover_map.hlsli"
#include "../materials/rain_ripples.hlsli"
#include "../shared.h"

#ifndef WATER_TRACE_STEPS
#define WATER_TRACE_STEPS 128
#endif

cbuffer g_CameraParameter : register(b0) {
  float4 g_CameraParameter[22] : packoffset(c0);  // 0..2 view, 3..5 inverse view, 14..17 inverse projection, 18..21 projection
}

cbuffer g_ReflectionParameter : register(b2) {
  float4 g_ReflectionParameter[9] : packoffset(c0);  // 3 fog color, 4 fog, 7 dynamic resolution, 8.x start level
}

cbuffer g_ScreenParameter : register(b3) {
  float4 g_ScreenParameter[1] : packoffset(c0);  // xy back buffer size
}

SamplerState g_SamplerHierarchicalZ_s : register(s0);
SamplerState g_SamplerReflection_s : register(s1);
Texture2D<float4> g_SamplerHierarchicalZ : register(t0);
Texture2D<float4> g_SamplerReflection : register(t1);
Texture2D<float4> g_WaterNormal : register(t20);  // mod: world space, waves included, a = 0: none
TextureCube<float4> g_Sky : register(t21);        // mod: water_sky.hpp, a = 0: none
Texture2D<float4> g_GBuffer3 : register(t22);     // mod: of the opaque scene, here the ground below the water
SamplerState g_Sky_s : register(s15);             // linear, with mips

static const float RIPPLE_STRENGTH = 2.f;   // against those of the puddles, waves hide them
static const float RIPPLE_LIGHT = 0.15f;    // share of the sky's light, by their slope
static const float RIPPLE_FRESNEL = 0.05f;  // least reflection the light is made up for

float LinearDepth(float z) {
  return (g_CameraParameter[16].z * z + g_CameraParameter[16].w) / (g_CameraParameter[17].z * z + g_CameraParameter[17].w);
}

float3 ProjectView(float3 view) {
  float4 clip = float4(dot(g_CameraParameter[18], float4(view, 1.f)), dot(g_CameraParameter[19], float4(view, 1.f)),
                       dot(g_CameraParameter[20], float4(view, 1.f)), dot(g_CameraParameter[21], float4(view, 1.f)));
  return clip.xyz / clip.w;
}

void main(
    float4 v0 : SV_POSITION0,
    float4 v1 : TEXCOORD0,
    float3 v2 : TEXCOORD1,
    float3 v3 : TEXCOORD2,
    out float4 o0 : SV_TARGET0) {
  const float2 resolution_scale = g_ReflectionParameter[7].xy;
  const int start_level = asint(g_ReflectionParameter[8].x);

  float3 normal = normalize(v2.xyz);
  float3 to_camera = normalize(-v3.xyz);
  float2 uv = v1.xy / v1.w * float2(0.5f, -0.5f) + 0.5f;
  float2 start_uv = uv * resolution_scale;
  float3 start = ProjectView(v3.xyz);

  // mod: interleaved gradient noise of the pixel position (vanilla fed it the scaled uv, which
  // barely changes between neighbors and showed as banding).
  float jitter = frac(52.9829189f * frac(dot(v0.xy, float2(0.06711056f, 0.00583715f)))) * 0.5f + 0.5f;

  // mod: the normal with the waves, bilinear: the texture has the full resolution. Hair and glass are in it
  // too: anything over 60 degrees off is not the water.
  float3 wave_normal = normal;
  float4 packed_normal = g_WaterNormal.SampleLevel(g_SamplerReflection_s, start_uv, 0.f);
  if (CUSTOM_WATER_WAVES > 0.f && packed_normal.a > 0.5f) {
    float3 world_normal = normalize(packed_normal.xyz * 2.f - 1.f);
    float3 view_normal = float3(dot(g_CameraParameter[0].xyz, world_normal), dot(g_CameraParameter[1].xyz, world_normal),
                                dot(g_CameraParameter[2].xyz, world_normal));
    if (dot(view_normal, normal) > 0.5f) {
      // The game's wave maps do not average out to flat water. Far away only their average is left, and at a small
      // angle it alone moves the reflections off the shore or turns them over. So there the average along the row
      // (water at about the same distance) is taken out. Only of the water: characters stand in the row too, with their
      // hair and feathers in the texture. They are nearer, or tilted more than far waves (25 degrees).
      float far_weight = 1.f - smoothstep(0.1f, 0.35f, abs(dot(normal, to_camera)));
      if (far_weight > 0.f) {
        float4 average = 0.f;
        [unroll]
        for (int tap = -4; tap <= 4; ++tap) {
          float2 tap_uv = start_uv + float2((tap + jitter - 0.75f) * 0.015f * resolution_scale.x, 0.f);
          float4 tap_normal = g_WaterNormal.SampleLevel(g_SamplerReflection_s, tap_uv, 0.f);
          float tap_depth = g_SamplerHierarchicalZ.SampleLevel(g_SamplerHierarchicalZ_s, tap_uv, start_level).x;
          tap_normal.xyz = normalize(tap_normal.xyz * 2.f - 1.f);
          if (tap_normal.a > 0.5f && dot(tap_normal.xyz, world_normal) > 0.9f && tap_depth < start.z * 1.02f
              && tap_uv.x > 0.f && tap_uv.x < resolution_scale.x) {
            average += float4(tap_normal.xyz, 1.f);
          }
        }
        average /= max(average.w, 1.f);
        float3 view_average = float3(dot(g_CameraParameter[0].xyz, average.xyz), dot(g_CameraParameter[1].xyz, average.xyz),
                                     dot(g_CameraParameter[2].xyz, average.xyz));
        view_normal = normalize(view_normal - (view_average - normal * dot(view_average, normal)) * far_weight);
      }
      wave_normal = normalize(lerp(normal, view_normal, CUSTOM_WATER_WAVES));
    }
  }

  // mod: how open the ground below the water is to the sky (the game's own value, baked into the meshes).
  bool has_ground = g_SamplerHierarchicalZ.SampleLevel(g_SamplerHierarchicalZ_s, start_uv, start_level).x > 0.f;
  float ground_open = (has_ground ? smoothstep(0.2f, 0.8f, LoadSkyVisibility(g_GBuffer3, start_uv)) : 1.f);

  // mod: rings of rain drops, on level water seen from above and not under roofs.
  float3 surface_normal = wave_normal;
  float3 world = float3(dot(g_CameraParameter[3], float4(v3.xyz, 1.f)), dot(g_CameraParameter[4], float4(v3.xyz, 1.f)),
                        dot(g_CameraParameter[5], float4(v3.xyz, 1.f)));
  float pixel_size = max(length(ddx(world.xz)), length(ddy(world.xz)));
  float2 ripples = 0.f;  // slope along world x and z
  [branch]
  if (CUSTOM_WATER_RIPPLES > 0.f && pixel_size < RIPPLE_WAVE_LENGTH * 0.5f && dot(normal, to_camera) > 0.f) {
    float3 world_up = float3(g_CameraParameter[0].y, g_CameraParameter[1].y, g_CameraParameter[2].y);
    // Like the drops over unknown ground (RainCover): low piers are roofs too.
    float cover = Cover(world, COVER_MIN_HEIGHT,
                        float3(g_CameraParameter[3].w, g_CameraParameter[4].w, g_CameraParameter[5].w));
    ripples = RainRipples(world.xz, pixel_size)
              * (CUSTOM_WATER_RIPPLES * RIPPLE_STRENGTH * (1.f - cover) * ground_open
                 * smoothstep(0.8f, 0.95f, dot(normal, world_up)));
    float3 tilt = float3(ripples.x, 0.f, ripples.y);
    wave_normal = normalize(wave_normal - float3(dot(g_CameraParameter[0].xyz, tilt), dot(g_CameraParameter[1].xyz, tilt),
                                                 dot(g_CameraParameter[2].xyz, tilt)));
  }

  float3 reflected = reflect(-to_camera, wave_normal);
  // mod: a wave tilted away sends the ray into the water, where the next wave reflects it up again.
  float3 up = (dot(normal, to_camera) < 0.f ? -normal : normal);
  reflected = normalize(reflected - 2.f * min(dot(reflected, up), 0.f) * up);

  // Ray in (scaled uv, depth), cut at the screen edges and the depth range.
  float3 direction = normalize(ProjectView(v3.xyz + reflected * 1000.f) - start);
  float2 direction_uv = direction.xy * resolution_scale * float2(0.5f, -0.5f);
  float2 to_far_edge = (resolution_scale - start_uv) / direction_uv;
  float2 to_near_edge = -start_uv / direction_uv;
  float ray_length = min(direction.x * resolution_scale.x >= 0.f ? to_far_edge.x : to_near_edge.x,
                     direction.y * resolution_scale.y <= 0.f ? to_far_edge.y : to_near_edge.y);
  ray_length = min(ray_length, direction.z >= 0.f ? start.z / direction.z : -(1.f - start.z) / direction.z);
  float3 ray = float3(direction_uv, direction.z) * (ray_length * 0.9f);

  int2 start_pixel = int2(start_uv * g_ScreenParameter[0].xy);
  int2 end_pixel = int2((uv * resolution_scale + ray.xy) * g_ScreenParameter[0].xy);
  int2 pixel_delta = abs(end_pixel - start_pixel);
  float3 pixel_step = ray * (jitter / (float)max(max(pixel_delta.x, pixel_delta.y), 1));

  // Hi-Z walk: step 2^(level + 1) pixels at the current level; in front of the cell: advance and
  // go up a level, behind it: stay and go down; below level 0 = hit.
  // mod: no steps for a ray towards the camera. Nothing can hit there (a hit is not nearer than the
  // water), and it would see the sides of things that face away from the camera.
  const int max_level = 3 - start_level;
  float3 position = float3(start_uv, start.z);
  float3 behind_position = position;
  int level = 0;
  bool hit = false;
  float hit_depth = 0.f;
  uint steps = 0u;
  [loop]
  while (reflected.z < 0.f && level >= 0 && steps < (uint)WATER_TRACE_STEPS) {
    int mip = level + start_level;
    float3 sample_position = position + exp2((float)(mip + 1)) * pixel_step;
    float cell_depth = g_SamplerHierarchicalZ.SampleLevel(g_SamplerHierarchicalZ_s, sample_position.xy, mip).x;
    if (cell_depth < sample_position.z) {
      position = sample_position;
      level = min(max_level, level + 1);
    } else if (start.z < cell_depth) {
      position = sample_position;
    } else {
      level -= 1;
      if (level < 0) {
        hit = true;
        hit_depth = cell_depth;
        behind_position = sample_position;
        break;
      }
    }
    steps += 1u;
  }

  float confidence = 0.f;
  float distance_to_hit = 0.f;
  if (hit) {
    // mod: binary refinement between the last position in front and the cell behind it, at the
    // finest level. Cells nearer than the water are passed like in the walk.
    [unroll]
    for (int i = 0; i < 4; ++i) {
      float3 middle = (position + behind_position) * 0.5f;
      float middle_depth = g_SamplerHierarchicalZ.SampleLevel(g_SamplerHierarchicalZ_s, middle.xy, start_level).x;
      if (middle_depth < middle.z || start.z < middle_depth) {
        position = middle;
      } else {
        behind_position = middle;
        hit_depth = middle_depth;
      }
    }
    // Thickness: the ray may pass behind the surface by 5 to 50 % of the distance to it (+1).
    float surface_depth = LinearDepth(hit_depth);
    distance_to_hit = max(abs(v3.z - surface_depth), 1.f);
    float tolerance = (min(distance_to_hit * 0.001f, 1.f) * 0.45f + 0.05f) * distance_to_hit + 1.f;
    confidence = saturate(tolerance - abs(LinearDepth(position.z) - surface_depth));
    if (steps == 0u) confidence = 0.f;
    if (any(position.xy < 0.f) || any(position.xy > 1.f)) confidence = 0.f;
  }

  // Only what is above the water plane (0.3 m tolerance) reflects.
  // mod: the surface that was hit (vanilla: the ray, which is above the plane anyway), its uv without the
  // dynamic resolution's scale, and the camera's side of the plane, also from below.
  float4 hit_view = float4(behind_position.xy / resolution_scale * float2(2.f, -2.f) + float2(-1.f, 1.f), hit_depth, 1.f);
  hit_view = float4(dot(g_CameraParameter[14], hit_view), dot(g_CameraParameter[15], hit_view),
                    dot(g_CameraParameter[16], hit_view), dot(g_CameraParameter[17], hit_view));
  hit_view /= hit_view.w;
  if (dot(hit_view.xyz - v3.xyz, up) < -0.3f) confidence = 0.f;

  // Fade over the outer 5 % of the screen height around the edges.
  float2 from_center = abs(position.xy - resolution_scale * 0.5f);
  confidence *= 1.f - saturate((max(from_center.x, from_center.y) - resolution_scale.y * 0.45f) / (resolution_scale.y * 0.05f));

  float3 color = g_SamplerReflection.Sample(g_SamplerReflection_s, position.xy).rgb * confidence;
  if (confidence > 0.f) {
    // Fog over the reflected path (from the water to the hit surface).
    float2 fog = clamp((float2(-v3.z, distance_to_hit - v3.z) - g_ReflectionParameter[4].y) * g_ReflectionParameter[4].x,
                       0.f, g_ReflectionParameter[3].w);
    color += (fog.y - fog.x) * (g_ReflectionParameter[3].xyz - color);
  }
  o0.rgb = color;
  // mod: fade by the steps used only over the last quarter (vanilla: past half).
  o0.a = confidence * saturate(4.f - 4.f * (float)steps / (float)WATER_TRACE_STEPS);

  // mod: the sky in place of what is missing. Certain where the ray leaves the screen in front of the sky:
  // what stands there ends below. Else something may be above the screen's edge: as open as the ground below the
  // water is to the sky, and not near the horizon (coasts, mountains).
  float3x3 view_to_world = float3x3(g_CameraParameter[0].xyz, g_CameraParameter[1].xyz, g_CameraParameter[2].xyz);
  float3 sky_direction = mul(reflected, view_to_world);
  float4 sky = g_Sky.Sample(g_Sky_s, sky_direction);
  if (CUSTOM_WATER_SKY > 0.f && sky.a > 0.f && sky_direction.y > 0.f) {
    float sky_seen = 0.f;
    if (reflected.z < 0.f) {
      float2 exit = start_uv + direction_uv * (ray_length * 0.98f);
      [unroll]
      for (int tap = -2; tap <= 2; ++tap) {
        float2 tap_uv = clamp(exit + float2(tap * 0.01f, 0.f) * resolution_scale, 0.f, resolution_scale * 0.999f);
        sky_seen += (g_SamplerHierarchicalZ.SampleLevel(g_SamplerHierarchicalZ_s, tap_uv, start_level).x <= 0.f ? 0.2f : 0.f);
      }
    }
    float open = ground_open * smoothstep(0.05f, 0.35f, sky_direction.y);
    float missing = (1.f - confidence) * lerp(open, 1.f, sky_seen) * CUSTOM_WATER_SKY;
    o0 += float4(sky.rgb, 1.f) * missing;
  }

  // mod: under a grey sky a bent reflection looks the same, and from above water reflects little. So the rings get light
  // from the sky on their far side. The surface shaders square the map and multiply it by a Fresnel table: divided
  // out here, as far as known (Schlick for water). Squared like the map's colors, which are weighted by the confidence.
  if (any(ripples != 0.f)) {
    float2 along = mul(-to_camera, view_to_world).xz;
    float3 sky_light = g_Sky.SampleLevel(g_Sky_s, float3(0.f, 1.f, 0.f), 8.f).rgb;
    float fresnel = 0.02f + 0.98f * pow(1.f - saturate(dot(surface_normal, to_camera)), 5.f);
    float3 light = sky_light * sky_light
                   * (dot(ripples, along) / max(length(along), 0.2f) * RIPPLE_LIGHT * o0.a * o0.a
                      / max(fresnel, RIPPLE_FRESNEL));
    o0.rgb = sqrt(max(o0.rgb * o0.rgb + light, 0.f));
  }
}
