#ifndef SRC_GAMES_FFXIV_MOTION_BLUR_HLSLI_
#define SRC_GAMES_FFXIV_MOTION_BLUR_HLSLI_
// Per pixel motion blur with a shutter speed, applied to the scene before the tone map (HDR, so
// bright lights streak correctly; the UI is drawn later and stays sharp).
// Own implementation of the reconstruction filter from McGuire, Hennessy, Bukowski, Osman,
// "A Reconstruction Filter for Plausible Motion Blur", I3D 2012. The tile/neighbor max passes are
// approximated by a sparse search around the pixel. Idea inspired by ReBlur (4lex4nder), no code used.
//
// Inputs pushed by the addon (captured at the game's AO temporal pass 0x595895C7):
//   t20: velocity (uv offset to the previous frame), t21: hardware depth (reversed, ~1 / view depth),
//   t22: the camera's part of the velocity (motion_blur.hpp), unbound if not written this frame.
// Each pixel blurs along its own screen motion (the velocity), scaled by Camera Motion Blur where
// it moves like the static world would with this camera (velocity == camera) and by Object Motion
// Blur where it moves on its own (velocity != camera: characters, mounts, NPCs, animations), faded
// between over 0.25 to 1 pixel of difference per 1/60 s (scaled by the frame time).
// Until Dec 2026 the blur vector was camera * Camera + (velocity - camera) * Object: a character
// the camera follows stands still on screen (velocity ~0), but its "object part" was -camera, so
// with Object Motion Blur it smeared like the background would (Red, Discord).

Texture2D<float4> g_ModVelocityT : register(t20);
Texture2D<float4> g_ModDepthT : register(t21);
Texture2D<float2> g_ModCameraVelocityT : register(t22);
static bool g_has_camera_velocity;

// Proportional to the view depth (reversed Z), only used for relative comparisons.
float MbDepth(float2 uv, uint2 size) {
  int2 p = clamp(int2(uv * float2(size)), 0, int2(size) - 1);
  return 1.f / max(g_ModDepthT.Load(int3(p, 0)).x, 1e-6f);
}

// Half blur vector in pixels (the blur covers x +- v), limited to max_radius.
float2 MbVelocity(float2 uv, uint2 size, float2 to_pixels, float max_radius) {
  int2 p = clamp(int2(uv * float2(size)), 0, int2(size) - 1);
  float2 v = g_ModVelocityT.Load(int3(p, 0)).xy;
  if (g_has_camera_velocity) {
    float2 camera = g_ModCameraVelocityT.Load(int3(p, 0));
    // Pixels per 1/60 s, so the 0.25..1 px split doesn't depend on the frame rate (static pixels
    // have velocity == camera exactly, so the scaling can't push them over).
    float own_motion = length((v - camera) * float2(size)) * (16.6667f / max(CUSTOM_FRAME_TIME_MS, 1.f));
    float object = saturate((own_motion - 0.25f) / 0.75f);
    v *= lerp(CUSTOM_MOTION_BLUR_CAMERA, CUSTOM_MOTION_BLUR_OBJECT, object);
  } else {
    v *= max(CUSTOM_MOTION_BLUR_CAMERA, CUSTOM_MOTION_BLUR_OBJECT);  // can't sort: the stronger one, 0 if both are off
  }
  v *= to_pixels;
  float len = length(v);
  return len > max_radius ? v * (max_radius / len) : v;
}

// 1 if a is in front of b, fading over a depth range relative to the nearer one.
float MbSoftDepthCompare(float za, float zb) {
  return saturate(1.f - (za - zb) / (0.05f * min(za, zb)));
}

float MbCone(float distance, float v_length) {
  return saturate(1.f - distance / max(v_length, 1e-4f));
}

float MbCylinder(float distance, float v_length) {
  v_length = max(v_length, 1e-4f);
  return 1.f - smoothstep(0.95f * v_length, 1.05f * v_length, distance);
}

// color: the pass input (gamma 2.0 encoded, as the game reads it). Returns the blurred color in
// the same encoding: averaged in linear (squared), so the rest of the tone map stays unchanged.
float3 ApplyMotionBlur(Texture2D<float4> color, SamplerState color_sampler, float2 uv, float3 center, float2 pixel) {
  [branch]
  if (CUSTOM_MOTION_BLUR == 0.f) return center;

  uint2 color_size, velocity_size, depth_size;
  color.GetDimensions(color_size.x, color_size.y);
  g_ModVelocityT.GetDimensions(velocity_size.x, velocity_size.y);
  g_ModDepthT.GetDimensions(depth_size.x, depth_size.y);
  if (velocity_size.x == 0u || depth_size.x == 0u) return center;  // not captured (yet)
  uint2 camera_size;
  g_ModCameraVelocityT.GetDimensions(camera_size.x, camera_size.y);
  g_has_camera_velocity = all(camera_size == velocity_size);

  // Shutter: exposure time / frame time = how many frames of motion the blur covers.
  float frame_seconds = max(CUSTOM_FRAME_TIME_MS, 1.f) * 0.001f;
  float frames = (1.f / max(CUSTOM_MOTION_BLUR_SHUTTER, 1.f)) / frame_seconds;
  float2 to_pixels = float2(color_size) * (0.5f * frames);  // half vector
  float max_radius = 0.05f * float(color_size.y);

  float2 v_center = MbVelocity(uv, velocity_size, to_pixels, max_radius);

  // Neighborhood max velocity (the paper's tile max + neighbor max): fast objects next to this
  // pixel blur over it. 8 directions, half the maximum radius away.
  float2 v_max = v_center;
  float2 pixel_size = 1.f / float2(color_size);
  [unroll]
  for (int d = 0; d < 8; ++d) {
    float angle = d * 0.785398163f;
    float2 offset = float2(cos(angle), sin(angle)) * (0.5f * max_radius) * pixel_size;
    float2 v = MbVelocity(uv + offset, velocity_size, to_pixels, max_radius);
    if (dot(v, v) > dot(v_max, v_max)) v_max = v;
  }
  float v_max_length = length(v_max);
  if (v_max_length < 0.5f) return center;

  float z_center = MbDepth(uv, depth_size);
  float v_center_length = max(length(v_center), 0.5f);

  float3 center_linear = center * center;
  float weight = 1.f / v_center_length;
  float3 sum = center_linear * weight;

  // Jitter per pixel and frame, the game's TAA averages the remaining noise.
  float2 noise_pixel = pixel + 5.588238f * CUSTOM_FRAME_INDEX;
  float jitter = frac(52.9829189f * frac(dot(noise_pixel, float2(0.06711056f, 0.00583715f)))) - 0.5f;

  const int samples = int(CUSTOM_MOTION_BLUR_SAMPLES);
  [loop]
  for (int i = 0; i < samples; ++i) {
    float t = lerp(-1.f, 1.f, (float(i) + jitter + 1.f) / float(samples + 1));
    float2 sample_uv = uv + v_max * t * pixel_size;
    float distance = abs(t) * v_max_length;

    float z_sample = MbDepth(sample_uv, depth_size);
    float v_sample_length = length(MbVelocity(sample_uv, velocity_size, to_pixels, max_radius));

    float front = MbSoftDepthCompare(z_sample, z_center);  // sample in front: its blur covers us
    float back = MbSoftDepthCompare(z_center, z_sample);   // sample behind: our blur reveals it
    float alpha = front * MbCone(distance, v_sample_length)
                  + back * MbCone(distance, v_center_length)
                  + MbCylinder(distance, v_sample_length) * MbCylinder(distance, v_center_length) * 2.f;

    float3 sample_color = max(color.SampleLevel(color_sampler, sample_uv, 0).rgb, 0.f);
    sum += sample_color * sample_color * alpha;
    weight += alpha;
  }
  return sqrt(sum / weight);
}

#endif  // SRC_GAMES_FFXIV_MOTION_BLUR_HLSLI_
