/*
 * Copyright (C) 2024 Ersh
 * SPDX-License-Identifier: MIT
 */

#define ImTextureID ImU64

#define DEBUG_LEVEL_0

#include <d3d11_1.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <format>
#include <shared_mutex>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <deps/imgui/imgui.h>
#include <include/reshade.hpp>

#include <embed/shaders.h>

#include "../../mods/shader.hpp"
#include "../../mods/swapchain.hpp"
#include "../../utils/platform.hpp"
#include "../../utils/random.hpp"
#include "../../utils/render.hpp"
#include "../../utils/settings.hpp"
#include "../../utils/state.hpp"
#include "../../utils/swapchain.hpp"
#include "./core/shader_injection.hpp"
#include "./shared.h"

#include "./ao/ao_full.hpp"
#include "./ao/ao_masks.hpp"
#include "./postprocess/bloom.hpp"
#include "./lighting/composite.hpp"
#include "./ui/debug_views.hpp"
#include "./core/d3d11_state_backup.hpp"
#include "./postprocess/dof.hpp"
#include "./postprocess/fog.hpp"
#include "./postprocess/light_shafts.hpp"
#include "./lighting/gi.hpp"
#include "./postprocess/motion_blur.hpp"
#include "./core/scene_capture.hpp"
#include "./core/previous_positions.hpp"
#include "./core/scene_color.hpp"
#include "./postprocess/scene_finish.hpp"
#include "./lighting/ssr.hpp"
#include "./lighting/water_reflections.hpp"
#include "./materials/irises.hpp"
#include "./lighting/light_prepass.hpp"
#include "./materials/material_pack.hpp"
#include "./ui/menu.hpp"
#include "./lighting/point_lights.hpp"
#include "./materials/parallax.hpp"
#include "./materials/puddles.hpp"
#include "./materials/pupils.hpp"
#include "./materials/rain.hpp"
#include "./materials/rain_light.hpp"
#include "./materials/snow.hpp"
#include "./ao/sky_occlusion.hpp"
#include "./tonemap/prism_custom.hpp"
#include "./user_settings.hpp"
#include "./ui/presets.hpp"
#include "./ui/info_page.hpp"
#include "./ui/performance.hpp"
#include "./ui/update_check.hpp"

namespace {

void OnToneMapDrawn(reshade::api::command_list* cmd_list) {
  debug_views::OnDrawn(cmd_list);
  scene_capture::OnToneMapDrawn(cmd_list);
  motion_blur::OnToneMapDrawn(cmd_list);
  puddles::OnToneMapDrawn();
}

bool OnToneMapDraw(reshade::api::command_list* cmd_list) {
  debug_views::OnDraw(cmd_list);
  water_reflections::OnToneMapDraw(cmd_list);  // clears t20 to t22, which the motion blur binds next
  motion_blur::OnToneMapDraw(cmd_list);
  return true;
}

bool OnAoMainPass(reshade::api::command_list* cmd_list) {
  if (shader_injection.custom_ao_debug == 1.f) debug_views::CaptureGameAo(cmd_list);
  // Half res GT-VBAO in the game's pass. With the full res passes active, the game's own result
  // is replaced anyway, so its pass stays vanilla (cheap, and the fallback if full res fails).
  return shader_injection.custom_ao_mode == 1.f && shader_injection.custom_ao_resolution == 0.f;
}

// Behind the game's AO main pass: the sky occlusion (CORTAO's main pass reads its horizons), then
// the full res AO's main and denoise passes (both need the game's AO constants that are still bound).
// Both time their passes themselves (performance.hpp: sky occlusion and CORTAO's main pass split).
void OnAoMainPassDrawn(reshade::api::command_list* cmd_list) {
  sky_occlusion::OnAoMainPassDrawn(cmd_list);
  ao_full::OnMainPassDrawn(cmd_list);
}

// Cutscene letterbox on displays wider than 16:9: the game renders the full width, then draws both
// bars as one indexed draw (2 quads, 12 indices) of its generic sprite shader 0xF902BB07 into the
// back buffer, right after the scene copy. The shader is used elsewhere too (offscreen, 3 vertices).
bool OnDrawIndexedLetterbox(reshade::api::command_list* cmd_list, uint32_t index_count, uint32_t, uint32_t,
                            int32_t, uint32_t) {
  if (user_settings::remove_cutscene_letterbox == 0.f || index_count != 12u) return false;
  return renodx::utils::state::GetCurrentShaderHash(cmd_list, reshade::api::pipeline_stage::pixel_shader) == 0xF902BB07u
         && renodx::utils::swapchain::HasBackBufferRenderTarget(cmd_list);
}

// Bounce light into the game's light buffer before the background composite (gi.hpp); the
// composite's pipeline state is restored before its own draw.
// Whether the mod's copy of the background composite draws (Composite_0x3ED01E99; composite.hpp binds
// its ambient probes and the screen space reflections): SSR, Multi-Bounce AO, Bent Normals, Specular
// Occlusion, the parallax sun shadows and heights need it, else the game's own one draws.
bool ReplaceComposite(reshade::api::command_list*) {
  return ssr::Enabled()
         || parallax::DecodeNeeded()
         || shader_injection.custom_ao_multi_bounce > 0.f
         || (ao_full::BentNormalsActive()
             && (shader_injection.custom_ao_bent_normals > 0.f
                 || shader_injection.custom_ao_specular_occlusion > 0.f));
}

// The copy only replaces the draw when its probes (and the SSR views) are bound: else the game's own
// composite draws (the copy would read no probes, far too dark). Not with parallax shadows or heights in the
// G-buffer: the game's one takes them for a sky visibility of up to 65504, one dark frame is better.
bool CompositeReady(reshade::api::command_list*) {
  return composite::state.bound || parallax::Encoding();
}

bool OnBackgroundCompositeDraw(reshade::api::command_list* cmd_list) {
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  {
    const performance::Scope scope(cmd_list, performance::GI_SSR_INPUTS, scene_color::Needed());
    scene_color::OnBackgroundCompositeDraw(context);
  }
  // SSR first: it reads the composite's pixel shader views, which the GI's draw into the light
  // buffer replaces (restored by the backup). SSR itself only runs compute passes (own backup).
  // The composite draws twice a frame; SSR runs at the first (timed per pass in ssr.hpp).
  ssr::OnBackgroundCompositeDraw(cmd_list);
  if (gi::Enabled() && !gi::state.ran_this_frame) {
    const performance::Scope scope(cmd_list, performance::GLOBAL_ILLUMINATION);
    const D3D11StateBackup state_backup(context);
    gi::OnBackgroundCompositeDraw(cmd_list);
  }
  // Behind both: this frame's view positions for next frame's reprojection checks.
  if (ssr::Ran() || (gi::Enabled() && gi::state.ran_this_frame)) {
    const performance::Scope scope(cmd_list, performance::GI_SSR_INPUTS);
    previous_positions::Copy(context);
  }
  composite::OnDraw(cmd_list, ReplaceComposite(cmd_list), ssr::CompositeViews(cmd_list),
                    ao_full::CompositeBentNormalView(cmd_list));
  parallax::OnCompositeDraw(cmd_list, composite::state.bound);
  puddles::OnBackgroundCompositeDraw(cmd_list);
  water_reflections::OnBackgroundCompositeDraw(cmd_list);
  rain_light::OnBackgroundCompositeDraw(cmd_list);
  return true;
}

// Sun light of the opaque scene: the G-buffers for the point lights, then the parallax sun shadows. Light shafts
// only from the variants with shadows, without them the whole air would be lit.
template <uint32_t kGBuffer1Slot, bool HAS_SHADOWS>
bool OnSunLightDraw(reshade::api::command_list* cmd_list) {
  light_prepass::OnSunLightDraw<kGBuffer1Slot>(cmd_list);
  parallax::OnSunLightDraw(cmd_list);
  if constexpr (HAS_SHADOWS) {
    light_shafts::OnSunLightDraw(cmd_list);
  }
  return true;
}

// Fog: the scene copy for Fog Hue Preservation belongs to the fog's row.
bool OnFogDraw(reshade::api::command_list* cmd_list) {
  const performance::Scope scope(cmd_list, performance::FOG, fog::Replaced() && shader_injection.custom_fog_hue > 0.f);
  return fog::OnDraw(cmd_list);
}

void OnFogDrawn(reshade::api::command_list* cmd_list) {
  fog::OnDrawn(cmd_list);
  light_shafts::OnFogDrawn(cmd_list);
}

void OnSceneToBackBufferDrawn(reshade::api::command_list* cmd_list) {
  // Timed only when it runs (its early return): once a frame, into the back buffer, with
  // sharpening, grain or ReShade Before UI on.
  const bool runs = (shader_injection.custom_film_grain != 0.f || shader_injection.custom_sharpening > 0.f
                     || scene_finish::render_reshade_before_ui != 0.f)
                    && !scene_finish::done_this_frame && renodx::utils::swapchain::HasBackBufferRenderTarget(cmd_list);
  const performance::Scope scope(cmd_list, performance::SCENE_FINISH, runs);
  scene_finish::OnSceneToBackBufferDrawn(cmd_list);
}

// Behind the eye adaptation pass (1x1, EyeAdaptation_0xB5910EBC): the next draw undoes this
// frame's damping with the setting it was made with; Reactive Pupils read the target back.
void OnEyeAdaptationDrawn(reshade::api::command_list* cmd_list) {
  shader_injection.custom_eye_adaptation_previous = shader_injection.custom_eye_adaptation;
  pupils::OnAdaptationDrawn(cmd_list, shader_injection.custom_eye_adaptation);
}

renodx::mods::shader::CustomShaders custom_shaders = {
    {0x85E777EF,
     {
         .crc32 = 0x85E777EF,
         .code = __0x85E777EF,
         .on_draw = &OnToneMapDraw,
         .on_drawn = &OnToneMapDrawn,
     }},  // Tone map (luminance tint LUT), motion blur inputs at t20/t21, AO / GI debug views at t10 / t11
    CustomShaderEntry(0xF8F57F0A),  // Saturate copy (SDR clip)
    {0x1F264D17,
     {
         .crc32 = 0x1F264D17,
         .code = __0x1F264D17,
         .on_draw = &debug_views::OnDraw,
         .on_drawn = &debug_views::OnDrawn,
     }},  // Color grading LUT + filters (7.2+), AO / GI debug views
    {0xB88AE7DF,
     {
         .crc32 = 0xB88AE7DF,
         .code = __0xB88AE7DF,
         .on_replace = &OnAoMainPass,
         .on_drawn = &OnAoMainPassDrawn,
     }},  // AO main pass (XeGTAO -> GT-VBAO), full res main + denoise + sky occlusion behind it
    {0x595895C7,
     {
         .crc32 = 0x595895C7,
         .on_draw = &motion_blur::OnAoTemporalDraw,
         .on_drawn =
             [](reshade::api::command_list* cmd_list) {
               const performance::Scope scope(cmd_list, performance::AMBIENT_OCCLUSION,
                                              ao_full::Enabled() && ao_full::state.spatial_ready);
               ao_full::OnTemporalPassDrawn(cmd_list);
             },
     }},  // AO temporal pass (not replaced), full res temporal behind it
    {0x4C699FFE,
     {
         .crc32 = 0x4C699FFE,
         .on_drawn =
             [](reshade::api::command_list* cmd_list) {
               {
                 const performance::Scope scope(cmd_list, performance::PUDDLES, puddles::Enabled());
                 puddles::OnVelocityPassDrawn(cmd_list);
               }
               const performance::Scope scope(cmd_list, performance::MOTION_BLUR, motion_blur::Enabled());
               motion_blur::OnVelocityPassDrawn(cmd_list);
             },
     }},  // Velocity buffer (not replaced), the first pass after the G-buffer: rain puddles, then the
          // camera only velocity (motion blur split)
    {0xC47369C6,
     {
         .crc32 = 0xC47369C6,
         .on_drawn =
             [](reshade::api::command_list* cmd_list) {
               const performance::Scope scope(cmd_list, performance::PUDDLES, puddles::Enabled());
               puddles::OnDepthCopyDrawn(cmd_list);
             },
     }},  // Depth copy (not replaced), the one behind the water: water map of the rain puddles
    {0x18A005E9,
     {
         .crc32 = 0x18A005E9,
         .on_draw = &ao_full::OnViewDepthDraw,
     }},  // Full res view depth (not replaced), capture of full res depth + normals
    {0xD31DE90F,
     {
         .crc32 = 0xD31DE90F,
         .code = __0xD31DE90F,
         .on_drawn =
             [](reshade::api::command_list* cmd_list) {
               const performance::Scope scope(cmd_list, performance::BLOOM, bloom::Enabled());
               bloom::OnBrightPassDrawn(cmd_list);
             },
     }},  // Bloom bright pass (threshold, knee), bloom pyramid behind it
    {0x1E38C801,
     {
         .crc32 = 0x1E38C801,
         .code = __0x1E38C801,
         .on_draw = &bloom::OnMergeDraw,
         .on_drawn = &bloom::OnMergeDrawn,
     }},  // Bloom merge (strength, saturation), pyramid result at t20
    CustomShaderEntry(0xFE5B6B3E),  // Bloom pass 1 vs (radius)
    CustomShaderEntry(0x9B242D09),  // Bloom pass 2 vs (radius)
    CustomShaderEntry(0xCDC56365),  // Vignette
    // Depth of field of the cutscenes and the group pose (dof.hpp): with Bokeh the game's blurs are
    // skipped and the composites are the mod's.
#define DOF_COC_ENTRY(crc) {crc, {.crc32 = crc, .code = __##crc, .on_replace = &dof::OnReplace, .on_draw = &dof::OnCocDraw}}
#define DOF_BLUR_ENTRY(crc) {crc, {.crc32 = crc, .on_draw = &dof::OnBlurDraw}}
#define DOF_COMPOSITE_ENTRY(crc, is_photo, has_front) \
  {crc,                                               \
   {.crc32 = crc,                                     \
    .code = __##crc,                                  \
    .on_replace = &dof::OnReplace,                    \
    .on_draw = &dof::OnCompositeDraw<is_photo, has_front>, \
    .on_drawn = &dof::OnCompositeDrawn}}
    {0x56524F7F, {.crc32 = 0x56524F7F, .on_draw = &dof::OnHalfDepthDraw}},  // half res view depth (not replaced)
    {0x8B24E473,
     {
         .crc32 = 0x8B24E473,
         .code = __0x8B24E473,
         .on_replace = &dof::OnCutsceneCocReplace,
         .on_draw = &dof::OnCutsceneCocDraw,
         .on_drawn = &dof::OnCutsceneCocDrawn,
     }},  // cutscenes: blur strength, from the full res depth
    DOF_COC_ENTRY(0x0AE6FB29),   // group pose: blur strength, focus from the lens
    DOF_COC_ENTRY(0x69DE11C5),   // the same with near and far ranges
    DOF_BLUR_ENTRY(0xDAF7FF4C),  // cutscenes: near / far split
    DOF_BLUR_ENTRY(0xA844A267),  // far blur
    DOF_BLUR_ENTRY(0xBE150F02),  // near blur
    DOF_BLUR_ENTRY(0xEFA7BAF7),  // group pose: half size, temporal
    DOF_BLUR_ENTRY(0x0A5FD916),  // near / far split
    DOF_BLUR_ENTRY(0x09783F01),  // blur
    DOF_BLUR_ENTRY(0xED812255),  // blur, back to a quarter
    DOF_COMPOSITE_ENTRY(0xD6180E59, false, true),   // cutscenes
    DOF_COMPOSITE_ENTRY(0x5230A842, false, false),  // far only
    DOF_COMPOSITE_ENTRY(0xBBC81D3A, true, true),    // group pose
    DOF_COMPOSITE_ENTRY(0x7958ED61, true, false),   // far only
#undef DOF_COMPOSITE_ENTRY
#undef DOF_BLUR_ENTRY
#undef DOF_COC_ENTRY
    // Scene copy into the back buffer (behind DLSS / without), vignette composite: ReShade before UI
#define SCENE_TO_BACK_BUFFER_ENTRY(crc) {crc, {.crc32 = crc, .on_drawn = &OnSceneToBackBufferDrawn}}
    SCENE_TO_BACK_BUFFER_ENTRY(0x6CFFD968),
    SCENE_TO_BACK_BUFFER_ENTRY(0xB0CE42B9),
    SCENE_TO_BACK_BUFFER_ENTRY(0x712EB335),
#undef SCENE_TO_BACK_BUFFER_ENTRY
    // Eye adaptation (1x1): Eye Adaptation damps the exposure; pupils read it back.
    {0xB5910EBC, {.crc32 = 0xB5910EBC, .code = __0xB5910EBC, .on_drawn = &OnEyeAdaptationDrawn}},
    // GI and SSR: previous frame's scene copied before the bloom is added (scene_color.hpp).
    {0x749A1AA3,
     {
         .crc32 = 0x749A1AA3,
         .on_draw =
             [](reshade::api::command_list* cmd_list) {
               const performance::Scope scope(cmd_list, performance::GI_SSR_INPUTS, scene_color::Needed());
               return scene_color::OnBloomCompositeDraw(cmd_list);
             },
     }},
    // Fullscreen fog (both variants): replaced only while Fog Strength / Hue Preservation differ from
    // vanilla; Hue Preservation gets the scene before the fog at t20 (fog.hpp).
    {0x57A9C406,
     {
         .crc32 = 0x57A9C406,
         .code = __0x57A9C406,
         .on_replace = &fog::OnReplace,
         .on_draw = &OnFogDraw,
         .on_drawn = &OnFogDrawn,
     }},
    {0x2C139559, {.crc32 = 0x2C139559, .on_draw = &light_shafts::OnVolumeDraw}},  // sun shadow volume (not replaced)
    {0xDB1A07BF,
     {
         .crc32 = 0xDB1A07BF,
         .code = __0xDB1A07BF,
         .on_replace = &fog::OnReplace,
         .on_draw = &OnFogDraw,
         .on_drawn = &fog::OnDrawn,
     }},
    // The game's own screen space reflections ("Real-time Reflections"), after the background
    // composite: specular weight, Hi-Z trace, 5x blur, resolve, blend onto the scene. Skipped while
    // the mod's SSR ran this frame (both would reflect, and the work would be wasted). Their
    // targets are read by nothing else; the normal buffer pass 0x9BDF8B36 stays (water reads it).
#define GAME_SSR_ENTRY(crc) {crc, {.crc32 = crc, .on_draw = [](reshade::api::command_list*) { return !ssr::Ran(); }}}
    GAME_SSR_ENTRY(0xDA88B885),  // specular weight
    GAME_SSR_ENTRY(0xD6B8B50C),  // Hi-Z trace
    GAME_SSR_ENTRY(0x3F769FD2),  // blur
    GAME_SSR_ENTRY(0x1EEB542F),  // blur
    GAME_SSR_ENTRY(0xBE761260),  // resolve by roughness
    GAME_SSR_ENTRY(0x79367196),  // blend onto the scene
#undef GAME_SSR_ENTRY
    // Water reflections (half resolution chain: mask 0x5F3C7F36, trace, 2x blur, mix; the water
    // surface shaders read the result). Trace and mix are the mod's while Water Reflections is on,
    // the mask only with Water Sky.
    {0x5F3C7F36, {.crc32 = 0x5F3C7F36, .code = __0x5F3C7F36, .on_replace = &water_reflections::OnReplaceMask}},
#define WATER_TRACE_ENTRY(crc)                            \
  {crc,                                                   \
   {                                                      \
       .crc32 = crc,                                      \
       .code = __##crc,                                   \
       .on_replace = &water_reflections::OnReplace,       \
       .on_draw = &water_reflections::OnTraceDraw,        \
       .on_drawn = &water_reflections::OnTraceDrawn,      \
   }}
    WATER_TRACE_ENTRY(0x5901A900),  // 64 steps
    WATER_TRACE_ENTRY(0xC7460E51),  // 32 steps (lower setting)
#undef WATER_TRACE_ENTRY
    {0x8DBE0BBF,
     {
         .crc32 = 0x8DBE0BBF,
         .code = __0x8DBE0BBF,
         .on_replace = &water_reflections::OnReplace,
         .on_draw = &water_full_resolution::OnMixDraw,
         .on_drawn = &water_reflections::OnMixDrawn,
     }},
    {0x9A2EEC52, {.crc32 = 0x9A2EEC52, .on_draw = &water_full_resolution::OnBlurDraw}},  // not replaced
    // The sky (not replaced): drawn once more for the water.
    {0xBA613B73, {.crc32 = 0xBA613B73, .on_drawn = &water_reflections::OnSkyDrawn}},
    {0xBAB25431, {.crc32 = 0xBAB25431, .on_drawn = &water_reflections::OnSkyDrawn}},  // two textures
    // The water into the second G-buffer (not replaced): its normals have the waves for the trace.
#define WATER_NORMAL_ENTRY(crc) {crc, {.crc32 = crc, .on_drawn = &water_reflections::OnWaterDrawn}}
    WATER_NORMAL_ENTRY(0x700EF5F3),
    WATER_NORMAL_ENTRY(0xED8BD360),
    WATER_NORMAL_ENTRY(0x00BFBD4A),
    WATER_NORMAL_ENTRY(0x99842DEF),
    WATER_NORMAL_ENTRY(0x3F7A2BBE),
    WATER_NORMAL_ENTRY(0x5DD5F428),
#undef WATER_NORMAL_ENTRY
    {0x3ED01E99,
     {
         .crc32 = 0x3ED01E99,
         .code = __0x3ED01E99,
         .on_replace = &CompositeReady,
         .on_draw = &OnBackgroundCompositeDraw,
         .on_drawn = &composite::OnDrawn,
     }},  // Background composite: GI and SSR passes before it; the mod's copy where a feature needs it (ReplaceComposite)
    CustomShaderEntry(0xF6E81A1B),  // Fullscreen gamma + filter LUT
    // Sun light (light pre-pass): diffuse BRDF and contact shadows. Every variant binds the material
    // G-buffers 1/2 at t4/t5 and captures them for the point lights drawn after it.
#define SUN_LIGHT_ENTRY(crc) {crc, {.crc32 = crc, .code = __##crc, .on_draw = &OnSunLightDraw<4u, true>, .on_drawn = &parallax::OnSunLightDrawn}}
    SUN_LIGHT_ENTRY(0x9DC59665),  // opaque, 3 fake specular lights (main)
    SUN_LIGHT_ENTRY(0xEEB01C17),  // opaque, 2 fake specular lights
    SUN_LIGHT_ENTRY(0xEFF706B6),  // opaque, 1 fake specular light
    SUN_LIGHT_ENTRY(0x5FA9D33C),  // underwater
    SUN_LIGHT_ENTRY(0x0E4B9506),  // underwater, 1 fake specular light
    SUN_LIGHT_ENTRY(0x71EEC21F),  // underwater, 2 fake specular lights
    SUN_LIGHT_ENTRY(0x6A2EEAD2),  // underwater, 3 fake specular lights
#undef SUN_LIGHT_ENTRY
    // The semi transparent layer has its own G-buffers: no parallax sun shadows.
    {0xABA675C4, {.crc32 = 0xABA675C4, .code = __0xABA675C4, .on_draw = &light_prepass::OnSunLightDraw<4u>}},
    // Sky visibility before the sun light: decodes G-buffer 3 .z while it holds the parallax sun shadows or heights.
    {0xADE72072,
     {
         .crc32 = 0xADE72072,
         .code = __0xADE72072,
         .on_replace = &parallax::OnSkyVisibilityReplace,
         .on_draw = &parallax::OnSkyVisibilityDraw,
     }},
};

bool initialized = false;
}  // namespace

// scRGB output: the back buffer itself is upgraded to FP16 and converted on present.
// Runs after everything that draws into the back buffer before ReShade's present event,
// including Dalamud's plugin windows, so they get the same decode as the game UI.
struct __declspec(uuid("1228220F-364A-46A2-BB29-1CCE591A018A")) DeviceData {
  std::vector<reshade::api::resource_view> swapchain_rtvs;
  reshade::api::pipeline final_pipeline = {};
  reshade::api::resource final_texture = {};
  reshade::api::resource_view final_texture_view = {};
  reshade::api::sampler final_texture_sampler = {};
  reshade::api::pipeline_layout final_layout = {};
};

constexpr reshade::api::pipeline_layout PIPELINE_LAYOUT{0};

void OnInitDevice(reshade::api::device* device) {
  auto* data = device->create_private_data<DeviceData>();

  {
    std::vector<reshade::api::pipeline_subobject> subobjects;

    reshade::api::shader_desc vs_desc = {};
    vs_desc.code = __final_vertex_shader.data();
    vs_desc.code_size = __final_vertex_shader.size();
    subobjects.push_back({reshade::api::pipeline_subobject_type::vertex_shader, 1, &vs_desc});

    reshade::api::shader_desc ps_desc = {};
    ps_desc.code = __final_pixel_shader.data();
    ps_desc.code_size = __final_pixel_shader.size();
    subobjects.push_back({reshade::api::pipeline_subobject_type::pixel_shader, 1, &ps_desc});

    reshade::api::format format = reshade::api::format::r16g16b16a16_float;
    subobjects.push_back({reshade::api::pipeline_subobject_type::render_target_formats, 1, &format});

    uint32_t num_vertices = 3;
    subobjects.push_back({reshade::api::pipeline_subobject_type::max_vertex_count, 1, &num_vertices});

    auto topology = reshade::api::primitive_topology::triangle_list;
    subobjects.push_back({reshade::api::pipeline_subobject_type::primitive_topology, 1, &topology});

    reshade::api::blend_desc blend_state = {};
    subobjects.push_back({reshade::api::pipeline_subobject_type::blend_state, 1, &blend_state});

    reshade::api::rasterizer_desc rasterizer_state = {};
    rasterizer_state.cull_mode = reshade::api::cull_mode::none;
    subobjects.push_back({reshade::api::pipeline_subobject_type::rasterizer_state, 1, &rasterizer_state});

    reshade::api::depth_stencil_desc depth_stencil_state = {};
    depth_stencil_state.depth_enable = false;
    depth_stencil_state.depth_write_mask = false;
    depth_stencil_state.depth_func = reshade::api::compare_op::always;
    depth_stencil_state.stencil_enable = false;
    subobjects.push_back({reshade::api::pipeline_subobject_type::depth_stencil_state, 1, &depth_stencil_state});

    device->create_pipeline(PIPELINE_LAYOUT, static_cast<uint32_t>(subobjects.size()), subobjects.data(), &data->final_pipeline);
  }

  {
    reshade::api::constant_range constants = {};
    constants.count = sizeof(shader_injection) / 4;  // matches the push in OnPresent
    constants.dx_register_index = 13;
    constants.visibility = reshade::api::shader_stage::vertex | reshade::api::shader_stage::pixel | reshade::api::shader_stage::compute;
    const reshade::api::pipeline_layout_param new_params(constants);
    device->create_pipeline_layout(1, &new_params, &data->final_layout);
  }
}

void OnDestroyDevice(reshade::api::device* device) {
  auto* data = device->get_private_data<DeviceData>();
  if (data == nullptr) return;
  device->destroy_pipeline(data->final_pipeline);
  device->destroy_pipeline_layout(data->final_layout);
  device->destroy_private_data<DeviceData>();
}

void OnDestroySwapchain(reshade::api::swapchain* swapchain, bool resize) {
  auto* device = swapchain->get_device();
  auto* data = device->get_private_data<DeviceData>();
  if (data == nullptr) return;

  for (const auto& rtv : data->swapchain_rtvs) {
    device->destroy_resource_view(rtv);
  }
  data->swapchain_rtvs.clear();

  if (data->final_texture_sampler.handle != 0u) {
    device->destroy_sampler(data->final_texture_sampler);
  }
  if (data->final_texture_view.handle != 0u) {
    device->destroy_resource_view(data->final_texture_view);
  }
  if (data->final_texture.handle != 0u) {
    device->destroy_resource(data->final_texture);
  }
  data->final_texture_sampler = {0u};
  data->final_texture_view = {0u};
  data->final_texture = {0u};
}

void OnInitSwapchain(reshade::api::swapchain* swapchain, bool resize) {
  auto* device = swapchain->get_device();
  auto* data = device->get_private_data<DeviceData>();
  if (data == nullptr) return;

  for (uint32_t i = 0; i < swapchain->get_back_buffer_count(); ++i) {
    auto back_buffer_resource = swapchain->get_back_buffer(i);
    auto back_buffer_desc = device->get_resource_desc(back_buffer_resource);
    auto desc = reshade::api::resource_view_desc(reshade::api::resource_view_type::texture_2d, reshade::api::format_to_default_typed(back_buffer_desc.texture.format), 0, 1, 0, 1);
    device->create_resource_view(back_buffer_resource, reshade::api::resource_usage::render_target, desc, &data->swapchain_rtvs.emplace_back());
  }

  auto back_buffer_desc = device->get_resource_desc(swapchain->get_back_buffer(0));
  reshade::api::resource_desc desc = {};
  desc.type = reshade::api::resource_type::texture_2d;
  desc.texture = {
      back_buffer_desc.texture.width,
      back_buffer_desc.texture.height,
      1,
      1,
      reshade::api::format_to_typeless(back_buffer_desc.texture.format),
      1,
  };
  desc.heap = reshade::api::memory_heap::gpu_only;
  desc.usage = reshade::api::resource_usage::copy_dest | reshade::api::resource_usage::shader_resource;
  desc.flags = reshade::api::resource_flags::none;
  const bool ok = device->create_resource(desc, nullptr, reshade::api::resource_usage::shader_resource, &data->final_texture)
                  && device->create_resource_view(data->final_texture, reshade::api::resource_usage::shader_resource, reshade::api::resource_view_desc(reshade::api::format_to_default_typed(desc.texture.format)), &data->final_texture_view)
                  && device->create_sampler({}, &data->final_texture_sampler);
  if (!ok) {
    // OnPresent skips the final pass without render targets.
    reshade::log::message(reshade::log::level::error, "ffxiv: failed to create the final pass resources");
    OnDestroySwapchain(swapchain, resize);
  }
}

// Windows HDR on/off can change at any time (Win+Alt+B): checked about every 2 seconds.
// With HDR off, SDR white is scRGB 1.0 = 80 nits, so all three brightness values are 80.
void UpdateDisplayMode(reshade::api::swapchain* swapchain) {
  static uint32_t frames_until_check = 0u;
  if (frames_until_check == 0u) {
    frames_until_check = 120u;
    auto info = renodx::utils::swapchain::GetDisplayInfo(swapchain);
    if (info.display_config.has_value()) {  // keep the last state if the display can't be queried
      const bool sdr = !info.hdr_supported || !info.hdr_enabled;
      if (!sdr && !user_settings::IsHdrDisplay()) {
        shader_injection.peak_white_nits = user_settings::peak_nits_setting->GetValue();
        shader_injection.diffuse_white_nits = user_settings::game_nits_setting->GetValue();
        shader_injection.graphics_white_nits = user_settings::ui_nits_setting->GetValue();
      }
      shader_injection.custom_sdr_display = sdr ? 1.f : 0.f;
    }
  }
  --frames_until_check;
  if (!user_settings::IsHdrDisplay()) {  // every frame: presets and resets write the bound values
    shader_injection.peak_white_nits = 80.f;
    shader_injection.diffuse_white_nits = 80.f;
    shader_injection.graphics_white_nits = 80.f;
  }
}

// Runs in both output modes (the final pass below only with scRGB).
void OnPresentAlways(reshade::api::command_queue* queue, reshade::api::swapchain* swapchain, const reshade::api::rect* source_rect, const reshade::api::rect* dest_rect, uint32_t dirty_rect_count, const reshade::api::rect* dirty_rects) {
  UpdateDisplayMode(swapchain);
  user_settings::ApplyDerivedSettings();
  update_check::Start();  // once per game start, if the player opted in
  static uint32_t frame = 0u;
  shader_injection.custom_frame_index = static_cast<float>(++frame % 64u);

  // Smoothed frame time for the motion blur shutter.
  static auto last = std::chrono::steady_clock::now();
  const auto now = std::chrono::steady_clock::now();
  const float ms = std::clamp(std::chrono::duration<float, std::milli>(now - last).count(), 1.f, 100.f);
  last = now;
  shader_injection.custom_frame_time_ms = shader_injection.custom_frame_time_ms <= 0.f
                                              ? ms
                                              : shader_injection.custom_frame_time_ms + (ms - shader_injection.custom_frame_time_ms) * 0.1f;
}

void OnPresent(reshade::api::command_queue* queue, reshade::api::swapchain* swapchain, const reshade::api::rect* source_rect, const reshade::api::rect* dest_rect, uint32_t dirty_rect_count, const reshade::api::rect* dirty_rects) {
  auto* device = queue->get_device();
  auto* cmd_list = queue->get_immediate_command_list();
  auto* data = device->get_private_data<DeviceData>();
  if (data == nullptr || data->swapchain_rtvs.empty()) return;

  auto back_buffer_resource = swapchain->get_current_back_buffer();
  auto back_buffer_desc = device->get_resource_desc(back_buffer_resource);
  if (back_buffer_desc.texture.format != reshade::api::format::r16g16b16a16_float
      && back_buffer_desc.texture.format != reshade::api::format::r16g16b16a16_typeless) return;

  {
    const reshade::api::resource resources[2] = {back_buffer_resource, data->final_texture};
    const reshade::api::resource_usage state_old[2] = {reshade::api::resource_usage::render_target, reshade::api::resource_usage::shader_resource};
    const reshade::api::resource_usage state_new[2] = {reshade::api::resource_usage::copy_source, reshade::api::resource_usage::copy_dest};

    cmd_list->barrier(2, resources, state_old, state_new);
    cmd_list->copy_texture_region(back_buffer_resource, 0, nullptr, data->final_texture, 0, nullptr);
    cmd_list->barrier(2, resources, state_new, state_old);
  }

  cmd_list->bind_pipeline(reshade::api::pipeline_stage::all_graphics, data->final_pipeline);

  reshade::api::render_pass_render_target_desc render_target = {};
  render_target.view = data->swapchain_rtvs.at(swapchain->get_current_back_buffer_index());
  cmd_list->begin_render_pass(1, &render_target, nullptr);

  cmd_list->push_descriptors(reshade::api::shader_stage::all_graphics, PIPELINE_LAYOUT, 0, reshade::api::descriptor_table_update{{}, 0, 0, 1, reshade::api::descriptor_type::texture_shader_resource_view, &data->final_texture_view});
  cmd_list->push_descriptors(reshade::api::shader_stage::all_graphics, PIPELINE_LAYOUT, 0, reshade::api::descriptor_table_update{{}, 0, 0, 1, reshade::api::descriptor_type::sampler, &data->final_texture_sampler});
  cmd_list->push_constants(reshade::api::shader_stage::all_graphics, data->final_layout, 0, 0, sizeof(shader_injection) / 4, &shader_injection);

  const reshade::api::viewport viewport = {
      0.0f, 0.0f,
      static_cast<float>(back_buffer_desc.texture.width),
      static_cast<float>(back_buffer_desc.texture.height),
      0.0f, 1.0f};
  cmd_list->bind_viewports(0, 1, &viewport);

  cmd_list->draw(3, 1, 0, 0);
  cmd_list->end_render_pass();
}

extern "C" __declspec(dllexport) constexpr const char* NAME = "RenoDX";
extern "C" __declspec(dllexport) constexpr const char* DESCRIPTION = "RenoDX for Final Fantasy XIV Online";

BOOL APIENTRY DllMain(HMODULE h_module, DWORD fdw_reason, LPVOID lpv_reserved) {
  switch (fdw_reason) {
    case DLL_PROCESS_ATTACH:
      if (!reshade::register_addon(h_module)) return FALSE;
      info_page::addon_module = h_module;

      if (!initialized) {
        menu::Configure(&user_settings::settings);
        menu::draw_info = &info_page::DrawInfo;
        menu::draw_performance = &performance::Draw;
        performance::addon_module = h_module;
        menu::info_badge = &update_check::Badge;
        renodx::mods::shader::force_pipeline_cloning = true;
        renodx::mods::shader::expected_constant_buffer_space = 50;
        renodx::mods::shader::expected_constant_buffer_index = 13;
        renodx::mods::shader::allow_multiple_push_constants = true;

        // Output mode is read once at startup (swap chain format can't change live).
        renodx::utils::settings::LoadSetting(renodx::utils::settings::global_name, user_settings::output_mode_setting);
        user_settings::active_output_mode = user_settings::output_mode_setting->GetValue();
        prism_custom::Load();
        user_settings::MigrateToneMapKeys();  // before renodx::utils::settings::Use loads the presets
        update_check::Load();
        shader_injection.custom_eye_adaptation_previous = 1.f;  // the target starts undamped
        user_settings::use_hdr10 = user_settings::active_output_mode >= 0.5f;
        shader_injection.swap_chain_output_preset = user_settings::use_hdr10 ? 1.f : 2.f;

        renodx::mods::swapchain::SetUseHDR10(user_settings::use_hdr10);
        renodx::mods::swapchain::use_resize_buffer = false;
        if (user_settings::use_hdr10) {
          // HDR10 (PQ, BT.2020) through the swap chain proxy.
          renodx::mods::swapchain::use_resource_cloning = true;
          renodx::mods::swapchain::expected_constant_buffer_index = 13;
          renodx::mods::swapchain::expected_constant_buffer_space = 50;
          renodx::mods::swapchain::swap_chain_proxy_shaders = {
              {
                  reshade::api::device_api::d3d11,
                  {
                      .vertex_shader = __swap_chain_proxy_vertex_shader_dx11,
                      .pixel_shader = __swap_chain_proxy_pixel_shader_dx11,
                  },
              },
          };
        }

        // Back buffer sized RGBA8/BGRA8 render targets (UI, final composition)
        renodx::mods::swapchain::resource_upgrade_infos.push_back({
            .old_format = reshade::api::format::r8g8b8a8_unorm,
            .new_format = reshade::api::format::r16g16b16a16_float,
            .use_resource_view_cloning = user_settings::use_hdr10,
            .usage_include = reshade::api::resource_usage::render_target,
        });
        renodx::mods::swapchain::resource_upgrade_infos.push_back({
            .old_format = reshade::api::format::b8g8r8a8_unorm,
            .new_format = reshade::api::format::r16g16b16a16_float,
            .use_resource_view_cloning = user_settings::use_hdr10,
            .usage_include = reshade::api::resource_usage::render_target,
        });

        initialized = true;
      }

      break;
    case DLL_PROCESS_DETACH:
      reshade::unregister_addon(h_module);
      break;
  }

  // ApplyDerivedSettings after the values are written: on load, on preset changes (settings::Use)
  // and on changes and resets in the menu (on_change_value, on_change runs before the write).
  renodx::utils::settings::Use(fdw_reason, &user_settings::settings, &user_settings::OnPresetOff, &presets::OnPresetChanged);
  menu::Use(fdw_reason);
  presets::Use(fdw_reason);
  renodx::mods::swapchain::Use(fdw_reason, &shader_injection);

  if (fdw_reason == DLL_PROCESS_ATTACH) {
    reshade::register_event<reshade::addon_event::present>(OnPresentAlways);
  } else if (fdw_reason == DLL_PROCESS_DETACH) {
    reshade::unregister_event<reshade::addon_event::present>(OnPresentAlways);
  }

  if (!user_settings::use_hdr10) {
    if (fdw_reason == DLL_PROCESS_ATTACH) {
      reshade::register_event<reshade::addon_event::init_device>(OnInitDevice);
      reshade::register_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      reshade::register_event<reshade::addon_event::init_swapchain>(OnInitSwapchain);
      reshade::register_event<reshade::addon_event::destroy_swapchain>(OnDestroySwapchain);
      reshade::register_event<reshade::addon_event::present>(OnPresent);
    } else if (fdw_reason == DLL_PROCESS_DETACH) {
      reshade::unregister_event<reshade::addon_event::init_device>(OnInitDevice);
      reshade::unregister_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      reshade::unregister_event<reshade::addon_event::init_swapchain>(OnInitSwapchain);
      reshade::unregister_event<reshade::addon_event::destroy_swapchain>(OnDestroySwapchain);
      reshade::unregister_event<reshade::addon_event::present>(OnPresent);
    }
  }
  if (fdw_reason == DLL_PROCESS_ATTACH) {
    for (const auto& sun : point_lights::kSuns) {
      auto& shader = custom_shaders[sun.crc32];
      shader = renodx::mods::shader::CustomShader{
          .crc32 = sun.crc32,
          .code = sun.code,
          .on_draw = (sun.gbuffer1_slot == 3u ? &light_prepass::OnSunLightDraw<3u> : &light_prepass::OnSunLightDraw<5u>),
      };
      if (sun.code.empty()) continue;  // fake specular only: doesn't use the sun's direction
      shader.on_draw = (sun.gbuffer1_slot == 3u ? &OnSunLightDraw<3u, false> : &OnSunLightDraw<5u, false>);
      shader.on_drawn = &parallax::OnSunLightDrawn;
    }
    // Lamp shadow and occlusion volume masks multiply in the AO; with the sky occlusion they read the
    // AO without it (y), like the generated lights.
    for (const auto& [crc32, code] : ao_masks::kShaders) {
      custom_shaders[crc32] = renodx::mods::shader::CustomShader{
          .crc32 = crc32,
          .code = code,
          .on_replace = [](reshade::api::command_list*) { return sky_occlusion::Enabled(); },
      };
    }
    for (const auto& [crc32, code] : irises::kShaders) {
      custom_shaders[crc32] = renodx::mods::shader::CustomShader{
          .crc32 = crc32,
          .code = code,
          .on_replace = [](reshade::api::command_list*) { return pupils::Enabled(); },
      };
    }
    for (const auto& [crc32, code] : rain::kShaders) {
      custom_shaders[crc32] = renodx::mods::shader::CustomShader{
          .crc32 = crc32,
          .code = code,
          .on_replace = &puddles::ReplaceRain,
          .on_draw = &puddles::OnRainDraw,
          .on_drawn = &puddles::OnRainDrawn,
      };
    }
    for (const auto& [crc32, code] : snow::kShaders) {
      custom_shaders[crc32] = renodx::mods::shader::CustomShader{
          .crc32 = crc32,
          .code = code,
          .on_replace = &puddles::ReplaceRain,
          .on_draw = &puddles::OnSnowDraw,
          .on_drawn = &puddles::OnRainDrawn,
      };
    }
    // External compressed point/spot/area light pack (renodx\ffxiv-point-lights.pak): validates
    // zero hash collisions before mutating custom_shaders.
    light_prepass::LoadPack(h_module);
    bool point_light_hashes_valid = true;
    for (const auto& entry : light_prepass::point_light_pack.entries) {
      if (custom_shaders.contains(entry.crc32)) {
        point_light_hashes_valid = false;
        break;
      }
    }
    if (!point_light_hashes_valid) {
      light_prepass::UnloadPack("conflicting pack hash (sun only)");
      reshade::log::message(reshade::log::level::warning,
                            "ffxiv: renodx\\ffxiv-point-lights.pak collides with an existing mod shader; ignoring pack");
    }
    for (const auto& entry : light_prepass::point_light_pack.entries) {
      const bool samples_ao = (entry.flags & light_prepass::kFlagSamplesAo) != 0u;
      custom_shaders[entry.crc32] = renodx::mods::shader::CustomShader{
          .crc32 = entry.crc32,
          .code = entry.code,
          .on_replace = (samples_ao ? &light_prepass::OnPointLightReplace<true>
                                    : &light_prepass::OnPointLightReplace<false>),
          .on_draw = &light_prepass::OnPointLightDraw,
      };
      if (samples_ao) {
        // The builder only writes packs with every AO-reading light (scripts/point_light_ao_hashes.txt).
        sky_occlusion::point_light_pack_loaded = true;
      }
    }
    // External compressed material shader pack (renodx\ffxiv-materials.pak): overrides the ~32
    // overlapping iris shaders with combined pupil + bent-normal/SO/multi-bounce variants.
    // Validate against existing mod hashes before mutating custom_shaders so a corrupt pack can
    // never overwrite unrelated mod passes or leave partial registrations behind.
    material_pack::Load(h_module, &shader_injection);
    bool material_hashes_valid = true;
    for (const auto& entry : material_pack::pack.entries) {
      if (!custom_shaders.contains(entry.crc32)) continue;
      const bool is_iris = (entry.flags & material_pack::kFlagIris) != 0u;
      bool is_embedded_iris = false;
      for (const auto& [iris_crc32, iris_code] : irises::kShaders) {
        if (iris_crc32 == entry.crc32) {
          is_embedded_iris = true;
          break;
        }
      }
      if (!is_iris || !is_embedded_iris) {
        material_hashes_valid = false;
        break;
      }
    }
    if (!material_hashes_valid) {
      material_pack::Unload("conflicting pack hash (world only)");
      reshade::log::message(reshade::log::level::warning,
                            "ffxiv: renodx\\ffxiv-materials.pak collides with an existing mod shader; ignoring pack");
    }
    for (const auto& entry : material_pack::pack.entries) {
      const bool is_iris = (entry.flags & material_pack::kFlagIris) != 0u;
      const bool has_multi_bounce = (entry.flags & material_pack::kFlagMultiBounce) != 0u;
      bool (*on_replace)(reshade::api::command_list*) = nullptr;
      bool (*on_draw)(reshade::api::command_list*) = nullptr;
      if (is_iris) {
        on_replace = (has_multi_bounce ? &material_pack::OnReplace<true, true>
                                       : &material_pack::OnReplace<true, false>);
        on_draw = (has_multi_bounce ? &material_pack::OnDraw<true, true> : &material_pack::OnDraw<true, false>);
      } else {
        on_replace = (has_multi_bounce ? &material_pack::OnReplace<false, true>
                                       : &material_pack::OnReplace<false, false>);
        on_draw = (has_multi_bounce ? &material_pack::OnDraw<false, true> : &material_pack::OnDraw<false, false>);
      }
      custom_shaders[entry.crc32] = renodx::mods::shader::CustomShader{
          .crc32 = entry.crc32,
          .code = entry.code,
          .on_replace = on_replace,
          .on_draw = on_draw,
          .on_drawn = &material_pack::OnDrawn,
      };
    }
    // External compressed parallax material pack (renodx\ffxiv-parallax.pak), checked the same way.
    parallax::Load(h_module);
    for (const auto& entry : parallax::pack.entries) {
      if (!custom_shaders.contains(entry.crc32)) continue;
      parallax::Unload("conflicting pack hash (vanilla parallax)");
      reshade::log::message(reshade::log::level::warning,
                            "ffxiv: renodx\\ffxiv-parallax.pak collides with an existing mod shader; ignoring pack");
      break;
    }
    for (const auto& entry : parallax::pack.entries) {
      custom_shaders[entry.crc32] = renodx::mods::shader::CustomShader{
          .crc32 = entry.crc32,
          .code = entry.code,
          .on_replace = &parallax::OnMaterialReplace,
      };
    }
  }
  if (fdw_reason == DLL_PROCESS_ATTACH) {
    // The game draws the mod replaces, timed for the Performance page (game passes): the few
    // fullscreen ones per draw, the point lights as spans (performance.hpp).
    // A hash missing from the table (e.g. renamed after a game patch) is logged and not timed.
    auto find_shader = [](uint32_t crc32) -> renodx::mods::shader::CustomShader* {
      const auto it = custom_shaders.find(crc32);
      if (it != custom_shaders.end()) return &it->second;
      reshade::log::message(reshade::log::level::warning,
                            std::format("ffxiv: performance timer for unknown shader 0x{:08X}", crc32).c_str());
      return nullptr;
    };
    auto time_draws = [&](uint32_t crc32, performance::Id id) {
      if (auto* shader = find_shader(crc32)) performance::TimeDraws(shader, id);
    };
    time_draws(0xB88AE7DF, performance::AO_PASS);
    time_draws(0xD31DE90F, performance::BLOOM_PASSES);
    time_draws(0x1E38C801, performance::BLOOM_PASSES);
    time_draws(0x3ED01E99, performance::BACKGROUND_COMPOSITE);
    time_draws(0x57A9C406, performance::FOG);
    time_draws(0xDB1A07BF, performance::FOG);
    for (const uint32_t crc32 : {0x8B24E473u, 0x0AE6FB29u, 0x69DE11C5u, 0xDAF7FF4Cu, 0xA844A267u, 0xBE150F02u, 0xEFA7BAF7u,
                                 0x0A5FD916u, 0x09783F01u, 0xED812255u, 0xD6180E59u, 0x5230A842u, 0xBBC81D3Au, 0x7958ED61u}) {
      time_draws(crc32, performance::DEPTH_OF_FIELD_PASSES);
    }
    time_draws(0x85E777EF, performance::TONE_MAP);
    time_draws(0x1F264D17, performance::COLOR_GRADING);
    for (const uint32_t crc32 : {0x5901A900u, 0xC7460E51u, 0x8DBE0BBFu}) {
      time_draws(crc32, performance::WATER_REFLECTIONS);
    }
    for (const uint32_t crc32 : {0x9DC59665u, 0xEEB01C17u, 0xEFF706B6u, 0xABA675C4u, 0x5FA9D33Cu, 0x0E4B9506u, 0x71EEC21Fu, 0x6A2EEAD2u}) {
      time_draws(crc32, performance::SUN_LIGHT);
    }
    for (const auto& [crc32, code] : rain::kShaders) {
      time_draws(crc32, performance::RAIN);
    }
    for (const auto& [crc32, code] : snow::kShaders) {
      time_draws(crc32, performance::RAIN);
    }
    for (const auto& sun : point_lights::kSuns) {
      if (!sun.code.empty()) {
        time_draws(sun.crc32, performance::SUN_LIGHT);
      }
    }
    for (const auto& entry : light_prepass::point_light_pack.entries) {
      if (auto* shader = find_shader(entry.crc32)) {
        performance::TimeSpans(shader, performance::POINT_LIGHTS);
      }
    }
  }
  renodx::mods::shader::Use(fdw_reason, custom_shaders, &shader_injection);
  performance::Use(fdw_reason);
  ao_full::Use(fdw_reason, &shader_injection);
  composite::Use(fdw_reason);
  fog::Use(fdw_reason, &shader_injection);
  light_shafts::Use(fdw_reason, &shader_injection);
  scene_color::Use(fdw_reason, &shader_injection);
  scene_finish::Use(fdw_reason, &shader_injection);
  previous_positions::Use(fdw_reason, &shader_injection);
  gi::Use(fdw_reason, &shader_injection);
  ssr::Use(fdw_reason, &shader_injection);
  motion_blur::Use(fdw_reason, &shader_injection);
  debug_views::Use(fdw_reason, &shader_injection);
  light_prepass::Use(fdw_reason, &shader_injection);
  sky_occlusion::Use(fdw_reason, &shader_injection);
  bloom::Use(fdw_reason, &shader_injection);
  dof::Use(fdw_reason, &shader_injection);
  water_reflections::Use(fdw_reason, &shader_injection);
  pupils::Use(fdw_reason, &shader_injection);
  parallax::Use(fdw_reason, &shader_injection);
  puddles::Use(fdw_reason, &shader_injection);
  rain_light::Use(fdw_reason, &shader_injection);
  renodx::utils::random::Use(fdw_reason, {&shader_injection.custom_random});

  if (fdw_reason == DLL_PROCESS_ATTACH) {
    reshade::register_event<reshade::addon_event::draw_indexed>(OnDrawIndexedLetterbox);
  } else if (fdw_reason == DLL_PROCESS_DETACH) {
    reshade::unregister_event<reshade::addon_event::draw_indexed>(OnDrawIndexedLetterbox);
    light_prepass::UnloadPack();
    material_pack::Unload();
    parallax::Unload();
  }

  return TRUE;
}
