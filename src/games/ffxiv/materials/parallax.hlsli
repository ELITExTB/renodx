#ifndef SRC_GAMES_FFXIV_MATERIALS_PARALLAX_HLSLI_
#define SRC_GAMES_FFXIV_MATERIALS_PARALLAX_HLSLI_
// Parallax occlusion mapping of the background materials (renodx\ffxiv-parallax.pak): the game's own
// march, optionally improved, and sun shadows inside the relief. scripts/build_parallax_pack.py puts
// TraceParallax in place of the game's block, once per texture layer. It also tells how high the pixel lies in
// the relief, for puddles and snow.

#include "./parallax_shadow.hlsli"

static const float RELIEF_CONTRAST = 3.f;  // a joint is a third of the height map's range below the stones around it

struct ParallaxHit {
  float2 offset;  // added to the uv
  float cavity;   // the game's darkening of hollows, 0..1
  float shadow;   // sun shadow by the relief, 0..1
  float height;   // of the relief against its surroundings, -1 (joint)..1, 0: flat or not known
};

// uv, uv_ddx, uv_ddy: undisplaced. view, sun: towards the camera / the sun along the axes of the uv
// (.z: the normal), sun = 0: no shadow. scale: the relief's depth in uv units. weight: the layer's
// share, 0..1. The height is the normal map's .z.
ParallaxHit TraceParallax(Texture2D<float4> normal_map, SamplerState normal_sampler, float2 uv, float2 uv_ddx,
                          float2 uv_ddy, float3 view, float3 sun, float n_dot_v, float scale, float weight) {
  ParallaxHit hit = (ParallaxHit)0;
  const bool improved = CUSTOM_PARALLAX != 0.f;
  const float max_mip = improved ? 5.f : 3.5f;

  float2 size;
  normal_map.GetDimensions(size.x, size.y);
  const float2 texel_ddx = uv_ddx * size;
  const float2 texel_ddy = uv_ddy * size;
  const float mip = max(0.5f * log2(max(dot(texel_ddx, texel_ddx), dot(texel_ddy, texel_ddy))), 0.f);

  [branch]
  if (n_dot_v * scale * weight > 0.f && mip < max_mip) {
    const float depth = scale * (improved ? CUSTOM_PARALLAX_DEPTH : 1.f);
    const float2 slope = view.xy / view.z * depth;  // uv per height

    // The game lowers the steps for weak layers and flat reliefs.
    const float hidden = 1.f - weight;
    const float flatness = 1.f - saturate(scale * 66.6666641f);
    const float step_share = (1.f - hidden * hidden) * (1.f - flatness * flatness);
    const float slant = 1.f - saturate(n_dot_v);
    float steps = (slant * slant * 42.f + 8.f) / (mip + 1.f) * step_share;
    float fade;
    if (improved) {
      // About a step per texel the ray crosses at this mip; never fewer than the game.
      steps = max(steps, min(length(slope * size) * exp2(-mip), 48.f) * step_share);
      fade = 1.f - smoothstep(1.5f, max_mip, mip);
    } else {
      const float t = (mip - 0.5f) / 3.f;  // not clamped, as the game
      fade = 1.f - t * t * (3.f - 2.f * t);
    }
    steps = max(steps, 1.f);

    // Down from the top (0.5) in equal steps until the ray is below the relief.
    const float step_height = 1.f / steps;
    float2 above = 0.5f;  // ray height, relief height: last sample above the relief
    float2 below = 0.5f;  // first one below
    [loop]
    for (float i = 0.f; i < steps; i += 1.f) {
      above = below;
      below.x = above.x - step_height;
      below.y = normal_map.SampleGrad(normal_sampler, uv + slope * below.x, uv_ddx, uv_ddy).z - 0.5f;
      if (below.x < below.y) break;
    }
    if (improved) {
      [unroll]
      for (int refinement = 0; refinement < 2; ++refinement) {
        const float over = above.x - above.y;
        const float under = below.y - below.x;
        const float total = over + under;
        const float share = (total > 0.f ? clamp(over / total, 0.05f, 0.95f) : 0.5f);
        float2 middle;
        middle.x = lerp(above.x, below.x, share);
        middle.y = normal_map.SampleGrad(normal_sampler, uv + slope * middle.x, uv_ddx, uv_ddy).z - 0.5f;
        if (middle.x < middle.y) {
          below = middle;
        } else {
          above = middle;
        }
      }
    }
    const float over = above.x - above.y;
    const float under = below.x - below.y;
    const float height = (over == under ? -0.5f : (below.x * over - above.x * under) / (over - under));
    hit.offset = height * fade * slope;

    const float2 cavity_uv = uv + hit.offset;
    const float corners = normal_map.SampleLevel(normal_sampler, cavity_uv, mip, int2(-1, -1)).z
                          + normal_map.SampleLevel(normal_sampler, cavity_uv, mip, int2(1, 1)).z
                          + normal_map.SampleLevel(normal_sampler, cavity_uv, mip, int2(-1, 1)).z
                          + normal_map.SampleLevel(normal_sampler, cavity_uv, mip, int2(1, -1)).z;
    const float center = normal_map.SampleLevel(normal_sampler, cavity_uv, mip).z;
    hit.cavity = saturate((corners - center * 4.f) * scale * 70.f);
    if (improved) {
      hit.cavity *= 1.f - smoothstep(3.f, max_mip, mip);  // the game cuts it off at its last mip
    }
    hit.offset *= saturate(n_dot_v * 5.f);
    if (CUSTOM_PARALLAX_HEIGHT > 0.f) {
      // Where the material's textures are read, not the cavity: at grazing angles that is somewhere else.
      const float2 surface_uv = uv + hit.offset;
      // The surroundings: an eighth of the texture, some stones with their joints.
      const float mean = normal_map.SampleLevel(normal_sampler, surface_uv,
                                                max(log2(max(size.x, size.y)) - 3.f, mip)).z;
      const float surface = normal_map.SampleLevel(normal_sampler, surface_uv, mip).z;
      hit.height = clamp((surface - mean) * RELIEF_CONTRAST, -1.f, 1.f) * (1.f - flatness) * saturate(fade);
    }

    // Up from the hit towards the sun; how far the relief rises above that ray gives a soft edge.
    [branch]
    if (CUSTOM_PARALLAX_SHADOW > 0.f && sun.z > 0.05f && fade > 0.01f) {
      const float shadow_mip = max(mip - 1.f, 0.f);
      const float2 start_uv = uv + hit.offset;
      const float start = normal_map.SampleLevel(normal_sampler, start_uv, shadow_mip).z - 0.5f;
      const float rise = 0.5f - start;
      const float2 sun_slope = sun.xy / max(sun.z, 0.15f) * depth;
      const float shadow_steps = clamp(ceil(length(sun_slope * size) * rise * exp2(-shadow_mip)), 4.f, 24.f);
      float blocked = 0.f;
      [loop]
      for (float j = 1.f; j < shadow_steps && blocked < 0.125f; j += 1.f) {
        const float up = rise * j / shadow_steps;
        const float relief = normal_map.SampleLevel(normal_sampler, start_uv + sun_slope * up, shadow_mip).z - 0.5f;
        blocked = max(blocked, relief - (start + up) - 0.015f);
      }
      hit.shadow = saturate(blocked * 8.f) * saturate(fade) * saturate((sun.z - 0.05f) * 8.f);
    }
  }
  return hit;
}

#endif  // SRC_GAMES_FFXIV_MATERIALS_PARALLAX_HLSLI_
