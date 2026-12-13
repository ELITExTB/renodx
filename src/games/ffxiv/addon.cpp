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
#include "./shader_injection.hpp"
#include "./shared.h"

#include "./ao_full.hpp"
#include "./ao_masks.hpp"
#include "./bloom.hpp"
#include "./composite.hpp"
#include "./d3d11_state_backup.hpp"
#include "./fog.hpp"
#include "./gi.hpp"
#include "./motion_blur.hpp"
#include "./scene_capture.hpp"
#include "./previous_positions.hpp"
#include "./scene_color.hpp"
#include "./scene_finish.hpp"
#include "./ssr.hpp"
#include "./irises.hpp"
#include "./menu.hpp"
#include "./point_lights.hpp"
#include "./pupils.hpp"
#include "./sky_occlusion.hpp"
#include "./user_settings.hpp"

namespace {

// AO debug view: the game's AO texture (u5 of the main pass; after its two denoise passes it
// holds the final, spatially denoised AO) shown in place of the image in the grading pass.
struct AoDebugView {
  reshade::api::resource resource = {0u};
  reshade::api::resource_view srv = {0u};
} ao_debug;

void ReleaseAoDebugView(reshade::api::device* device) {
  if (ao_debug.srv.handle != 0u) device->destroy_resource_view(ao_debug.srv);
  ao_debug = {};
}

void CaptureAoTexture(reshade::api::command_list* cmd_list) {
  auto uav = renodx::utils::state::GetBoundResourceView(
      cmd_list, reshade::api::shader_stage::compute, reshade::api::descriptor_type::unordered_access_view, 5u);
  if (uav.handle == 0u) return;
  auto* device = cmd_list->get_device();
  auto resource = device->get_resource_from_view(uav);
  if (resource.handle == 0u) return;
  if (resource.handle == ao_debug.resource.handle && ao_debug.srv.handle != 0u) return;

  ReleaseAoDebugView(device);
  auto desc = device->get_resource_desc(resource);
  reshade::api::resource_view srv = {0u};
  if (device->create_resource_view(
          resource, reshade::api::resource_usage::shader_resource,
          reshade::api::resource_view_desc(reshade::api::format_to_default_typed(desc.texture.format)), &srv)) {
    ao_debug.resource = resource;
    ao_debug.srv = srv;
  }
}

// Debug views of the tone map pass: AO at t10, GI at t11.
void PushDebugView(reshade::api::command_list* cmd_list, uint32_t slot, reshade::api::resource_view view) {
  cmd_list->push_descriptors(
      reshade::api::shader_stage::pixel, reshade::api::pipeline_layout{0u}, 0,
      reshade::api::descriptor_table_update{{}, slot, 0, 1, reshade::api::descriptor_type::texture_shader_resource_view, &view});
}

// Material G-buffers for the light pre-pass lights (not all of them bind them): captured at the
// sun draw, which comes first in the light pre-pass, and pushed to t20/t21. Every sun variant
// captures (the shadowless ones from point_lights::kSuns bind them at t3 or t5); kGBuffer1Slot is
// its G-buffer 1 register (G-buffer 2 follows). Dropped at present: stale views would show whatever the game reuses those
// textures for.
struct LightGBuffers {
  reshade::api::resource_view gbuffer1 = {0u};
  reshade::api::resource_view gbuffer2 = {0u};
} light_gbuffers;

template <uint32_t kGBuffer1Slot>
bool OnSunLightDraw(reshade::api::command_list* cmd_list) {
  light_gbuffers.gbuffer1 = renodx::utils::state::GetBoundResourceView(
      cmd_list, reshade::api::shader_stage::pixel, reshade::api::descriptor_type::shader_resource_view, kGBuffer1Slot);
  light_gbuffers.gbuffer2 = renodx::utils::state::GetBoundResourceView(
      cmd_list, reshade::api::shader_stage::pixel, reshade::api::descriptor_type::shader_resource_view, kGBuffer1Slot + 1u);
  return true;
}

// Also replaced while the sky occlusion is on: the generated lights read the AO without it (.y).
bool OnPointLightReplace(reshade::api::command_list*) {
  return shader_injection.custom_brdf_diffuse != 0.f
         || (shader_injection.custom_sss != 0.f && shader_injection.custom_sss_point_lights != 0.f
             && shader_injection.custom_sss_strength > 0.f)
         || sky_occlusion::Enabled();
}

bool OnPointLightDraw(reshade::api::command_list* cmd_list) {
  if (shader_injection.custom_brdf_diffuse == 0.f) return true;
  // Always bind both slots: without captured G-buffers they are cleared (the shader then stays
  // vanilla), otherwise the bloom pyramid or the motion blur inputs could still be bound there.
  const bool ready = light_gbuffers.gbuffer1.handle != 0u && light_gbuffers.gbuffer2.handle != 0u;
  reshade::api::resource_view views[2] = {ready ? light_gbuffers.gbuffer1 : reshade::api::resource_view{0u},
                                          ready ? light_gbuffers.gbuffer2 : reshade::api::resource_view{0u}};
  cmd_list->push_descriptors(
      reshade::api::shader_stage::pixel, reshade::api::pipeline_layout{0u}, 0,
      reshade::api::descriptor_table_update{{}, 20, 0, 2, reshade::api::descriptor_type::texture_shader_resource_view, views});
  return true;
}

// Motion blur inputs, bound by the game's AO temporal pass 0x595895C7 (compute t0 velocity,
// t3 hardware depth), pushed to the tone map at t20/t21.
struct {
  reshade::api::resource_view velocity = {0u};
  reshade::api::resource_view depth = {0u};
} motion_blur_inputs;

bool OnAoTemporalDraw(reshade::api::command_list* cmd_list) {
  motion_blur_inputs.velocity = renodx::utils::state::GetBoundResourceView(
      cmd_list, reshade::api::shader_stage::compute, reshade::api::descriptor_type::shader_resource_view, 0u);
  motion_blur_inputs.depth = renodx::utils::state::GetBoundResourceView(
      cmd_list, reshade::api::shader_stage::compute, reshade::api::descriptor_type::shader_resource_view, 3u);
  return true;
}

reshade::api::resource_view AoDebugSource() {
  if (ao_full::Active()) return ao_full::ResultView();
  return ao_debug.srv;
}

// AO debug view at t10 of the tone map pass and the grading pass. The tone map always runs, the
// grading pass is skipped in some areas (housing, gpose, some open world zones); where it runs it
// shows the same view again on top of the tone map's.
bool OnAoDebugDraw(reshade::api::command_list* cmd_list) {
  if (shader_injection.custom_ao_debug != 0.f) {
    auto view = AoDebugSource();
    if (view.handle != 0u) PushDebugView(cmd_list, 10u, view);
  }
  return true;
}

void OnAoDebugDrawn(reshade::api::command_list* cmd_list) {
  if (shader_injection.custom_ao_debug != 0.f && AoDebugSource().handle != 0u) {
    PushDebugView(cmd_list, 10u, {0u});
  }
}

// AO and GI debug views, for the tone map and the grading pass.
void OnDebugViewsDrawn(reshade::api::command_list* cmd_list) {
  OnAoDebugDrawn(cmd_list);
  if (shader_injection.custom_gi_debug != 0.f) {
    PushDebugView(cmd_list, 11u, {0u});
  }
}

bool OnDebugViewsDraw(reshade::api::command_list* cmd_list) {
  OnAoDebugDraw(cmd_list);
  if (shader_injection.custom_gi_debug != 0.f) {
    PushDebugView(cmd_list, 11u, gi::DebugView());
  }
  return true;
}

void OnToneMapDrawn(reshade::api::command_list* cmd_list) {
  OnDebugViewsDrawn(cmd_list);
  scene_capture::OnToneMapDrawn(cmd_list);
  // The camera velocity is written as a compute UAV next frame.
  if (motion_blur::CameraVelocityView().handle != 0u) PushDebugView(cmd_list, 22u, {0u});
}

bool OnToneMapDraw(reshade::api::command_list* cmd_list) {
  OnDebugViewsDraw(cmd_list);
  if (shader_injection.custom_motion_blur == 0.f) return true;
  // Always bind all slots: without captured inputs they are cleared (the shader then skips the
  // blur, or the camera / object split), otherwise the point lights' G-buffers could still be
  // bound at t20/t21.
  const bool ready = motion_blur_inputs.velocity.handle != 0u && motion_blur_inputs.depth.handle != 0u;
  reshade::api::resource_view views[3] = {ready ? motion_blur_inputs.velocity : reshade::api::resource_view{0u},
                                          ready ? motion_blur_inputs.depth : reshade::api::resource_view{0u},
                                          motion_blur::CameraVelocityView()};
  cmd_list->push_descriptors(
      reshade::api::shader_stage::pixel, reshade::api::pipeline_layout{0u}, 0,
      reshade::api::descriptor_table_update{{}, 20, 0, 3, reshade::api::descriptor_type::texture_shader_resource_view, views});
  return true;
}

void OnDestroyResourceViewLights(reshade::api::device*, reshade::api::resource_view view) {
  if (view.handle == light_gbuffers.gbuffer1.handle) light_gbuffers.gbuffer1 = {0u};
  if (view.handle == light_gbuffers.gbuffer2.handle) light_gbuffers.gbuffer2 = {0u};
  if (view.handle == motion_blur_inputs.velocity.handle) motion_blur_inputs.velocity = {0u};
  if (view.handle == motion_blur_inputs.depth.handle) motion_blur_inputs.depth = {0u};
}

bool OnAoMainPass(reshade::api::command_list* cmd_list) {
  if (shader_injection.custom_ao_debug != 0.f) CaptureAoTexture(cmd_list);
  // Half res GT-VBAO in the game's pass. With the full res passes active, the game's own result
  // is replaced anyway, so its pass stays vanilla (cheap, and the fallback if full res fails).
  return shader_injection.custom_ao_mode == 1.f && shader_injection.custom_ao_resolution == 0.f;
}

// Behind the game's AO main pass: the sky occlusion (CORTAO's main pass reads its horizons), then
// the full res AO's main and denoise passes (both need the game's AO constants that are still bound).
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

void OnDestroyResource(reshade::api::device* device, reshade::api::resource resource) {
  if (resource.handle != 0u && resource.handle == ao_debug.resource.handle) ReleaseAoDebugView(device);
}

void OnDestroyDeviceAoDebug(reshade::api::device* device) {
  ReleaseAoDebugView(device);
}

// Bounce light into the game's light buffer before the background composite (gi.hpp); the
// composite's pipeline state is restored before its own draw.
// A/B test of the mod's copy of the background composite (Composite_0x3ED01E99; composite.hpp binds
// its ambient probes and the screen space reflections). SSR needs the copy too.

bool ReplaceComposite(reshade::api::command_list*) {
  return user_settings::replace_composite != 0.f || ssr::Enabled();
}

// Water reflections: the mod's trace and mix in the game's half resolution water chain
// (water_reflection_trace.hlsli, WaterReflectionMix_0x8DBE0BBF). Off = vanilla.

bool ReplaceWaterReflections(reshade::api::command_list*) {
  return user_settings::water_reflections != 0.f;
}

bool OnBackgroundCompositeDraw(reshade::api::command_list* cmd_list) {
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  scene_color::OnBackgroundCompositeDraw(context);
  // SSR first: it reads the composite's pixel shader views, which the GI's draw into the light
  // buffer replaces (restored by the backup). SSR itself only runs compute passes (own backup).
  ssr::OnBackgroundCompositeDraw(cmd_list);
  if (gi::Enabled() && !gi::state.ran_this_frame) {
    const D3D11StateBackup state_backup(context);
    gi::OnBackgroundCompositeDraw(cmd_list);
  }
  // Behind both: this frame's view positions for next frame's reprojection checks.
  if (ssr::Ran() || (gi::Enabled() && gi::state.ran_this_frame)) previous_positions::Copy(context);
  composite::OnDraw(cmd_list, ReplaceComposite(cmd_list), ssr::CompositeView(cmd_list));
  return true;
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
         .on_draw = &OnDebugViewsDraw,
         .on_drawn = &OnDebugViewsDrawn,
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
         .on_draw = &OnAoTemporalDraw,
         .on_drawn = &ao_full::OnTemporalPassDrawn,
     }},  // AO temporal pass (not replaced), full res temporal behind it
    {0x4C699FFE,
     {
         .crc32 = 0x4C699FFE,
         .on_drawn = &motion_blur::OnVelocityPassDrawn,
     }},  // Velocity buffer (not replaced), camera only velocity behind it (motion blur split)
    {0x18A005E9,
     {
         .crc32 = 0x18A005E9,
         .on_draw = &ao_full::OnViewDepthDraw,
     }},  // Full res view depth (not replaced), capture of full res depth + normals
    {0xD31DE90F,
     {
         .crc32 = 0xD31DE90F,
         .code = __0xD31DE90F,
         .on_drawn = &bloom::OnBrightPassDrawn,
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
    // Scene copy into the back buffer (behind DLSS / without), vignette composite: ReShade before UI
    {0x6CFFD968, {.crc32 = 0x6CFFD968, .on_drawn = &scene_finish::OnSceneToBackBufferDrawn}},
    {0xB0CE42B9, {.crc32 = 0xB0CE42B9, .on_drawn = &scene_finish::OnSceneToBackBufferDrawn}},
    {0x712EB335, {.crc32 = 0x712EB335, .on_drawn = &scene_finish::OnSceneToBackBufferDrawn}},
    {0xB5910EBC, {.crc32 = 0xB5910EBC, .on_drawn = &pupils::OnAdaptationDrawn}},  // eye adaptation (1x1)
    // GI and SSR: previous frame's scene copied before the bloom is added (scene_color.hpp).
    {0x749A1AA3, {.crc32 = 0x749A1AA3, .on_draw = &scene_color::OnBloomCompositeDraw}},
    // Fullscreen fog (both variants): replaced only while Fog Strength / Hue Preservation differ from
    // vanilla; Hue Preservation gets the scene before the fog at t20 (fog.hpp).
    {0x57A9C406,
     {
         .crc32 = 0x57A9C406,
         .code = __0x57A9C406,
         .on_replace = &fog::OnReplace,
         .on_draw = &fog::OnDraw,
         .on_drawn = &fog::OnDrawn,
     }},
    {0xDB1A07BF,
     {
         .crc32 = 0xDB1A07BF,
         .code = __0xDB1A07BF,
         .on_replace = &fog::OnReplace,
         .on_draw = &fog::OnDraw,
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
    // surface shaders read the result). Trace and mix are the mod's while Water Reflections is on.
#define WATER_REFLECTION_ENTRY(crc) {crc, {.crc32 = crc, .code = __##crc, .on_replace = &ReplaceWaterReflections}}
    WATER_REFLECTION_ENTRY(0x5901A900),  // trace, 64 steps
    WATER_REFLECTION_ENTRY(0xC7460E51),  // trace, 32 steps (lower setting)
    WATER_REFLECTION_ENTRY(0x8DBE0BBF),  // mix of trace and blur
#undef WATER_REFLECTION_ENTRY
    {0x3ED01E99,
     {
         .crc32 = 0x3ED01E99,
         .code = __0x3ED01E99,
         .on_replace = &ReplaceComposite,
         .on_draw = &OnBackgroundCompositeDraw,
         .on_drawn = &composite::OnDrawn,
     }},  // Background composite: GI and SSR passes before it; the mod's copy with SSR (or the A/B test)
    CustomShaderEntry(0xF6E81A1B),  // Fullscreen gamma + filter LUT
    // Sun light (light pre-pass): diffuse BRDF and contact shadows. Every variant binds the material
    // G-buffers 1/2 at t4/t5 and captures them for the point lights drawn after it.
#define SUN_LIGHT_ENTRY(crc) {crc, {.crc32 = crc, .code = __##crc, .on_draw = &OnSunLightDraw<4u>}}
    SUN_LIGHT_ENTRY(0x9DC59665),  // opaque, 3 fake specular lights (main)
    SUN_LIGHT_ENTRY(0xEEB01C17),  // opaque, 2 fake specular lights
    SUN_LIGHT_ENTRY(0xEFF706B6),  // opaque, 1 fake specular light
    SUN_LIGHT_ENTRY(0xABA675C4),  // semi transparent layer
    SUN_LIGHT_ENTRY(0x5FA9D33C),  // underwater
    SUN_LIGHT_ENTRY(0x0E4B9506),  // underwater, 1 fake specular light
    SUN_LIGHT_ENTRY(0x71EEC21F),  // underwater, 2 fake specular lights
    SUN_LIGHT_ENTRY(0x6A2EEAD2),  // underwater, 3 fake specular lights
#undef SUN_LIGHT_ENTRY
};


bool initialized = false;
bool use_hdr10 = false;
HMODULE addon_module = nullptr;

// RenoDX always starts on preset 1; the active preset is stored and, with Remember Last Preset
// (global setting, off by default like other RenoDX mods), restored at the next start.
void OnPresetChanged() {
  user_settings::ApplyDerivedSettings();
  reshade::set_config_value(nullptr, renodx::utils::settings::global_name.c_str(), "SelectedPreset",
                            renodx::utils::settings::preset_index);
}


// Preset hotkeys (global, unbound by default): one key per preset (Off, 1, 2, 3), optionally with
// Ctrl / Shift / Alt. Stored as virtual key | 0x100 Ctrl | 0x200 Shift | 0x400 Alt in the renodx
// config section (PresetHotkey0..3). Bound on the Info page; checked every frame, also with the
// overlay closed, but not while a text field of the overlay has the keyboard.
constexpr uint32_t kHotkeyCtrl = 0x100u;
constexpr uint32_t kHotkeyShift = 0x200u;
constexpr uint32_t kHotkeyAlt = 0x400u;
std::array<uint32_t, 4> preset_hotkeys = {};
int hotkey_capture = -1;              // preset whose key is being set, -1 = none
uint64_t hotkey_capture_tick = 0u;    // last frame the capture was drawn: left the page, closed: cancelled
bool hotkey_capture_done = false;     // the key just bound must not also switch presets

std::string HotkeyName(uint32_t hotkey) {
  if (hotkey == 0u) return "None";
  std::string name;
  if ((hotkey & kHotkeyCtrl) != 0u) name += "Ctrl + ";
  if ((hotkey & kHotkeyShift) != 0u) name += "Shift + ";
  if ((hotkey & kHotkeyAlt) != 0u) name += "Alt + ";
  const UINT key = hotkey & 0xFFu;
  LONG scan_code = static_cast<LONG>(MapVirtualKeyW(key, MAPVK_VK_TO_VSC)) << 16;
  // Keys of the extended block (arrows, Insert ... Page Down, numpad divide) need the extended bit.
  if ((key >= VK_PRIOR && key <= VK_DOWN) || key == VK_INSERT || key == VK_DELETE || key == VK_DIVIDE) {
    scan_code |= 1 << 24;
  }
  // Wide name converted to UTF-8 for ImGui (the ANSI one breaks keys like Ä on German layouts).
  std::array<wchar_t, 64> key_name = {};
  std::array<char, 256> utf8 = {};
  if (GetKeyNameTextW(scan_code, key_name.data(), static_cast<int>(key_name.size())) > 0
      && WideCharToMultiByte(CP_UTF8, 0, key_name.data(), -1, utf8.data(), static_cast<int>(utf8.size()), nullptr, nullptr) > 0) {
    name += utf8.data();
  } else {
    name += "Key " + std::to_string(key);
  }
  return name;
}

void SwitchPreset(int preset) {
  if (preset == renodx::utils::settings::preset_index) return;
  renodx::utils::settings::preset_index = preset;
  if (preset == 0) {
    user_settings::OnPresetOff();
  } else {
    renodx::utils::settings::LoadSettings(renodx::utils::settings::GetCurrentPresetName());
  }
  OnPresetChanged();
}

uint32_t HeldModifiers(reshade::api::effect_runtime* runtime) {
  return (runtime->is_key_down(VK_CONTROL) ? kHotkeyCtrl : 0u) | (runtime->is_key_down(VK_SHIFT) ? kHotkeyShift : 0u)
         | (runtime->is_key_down(VK_MENU) ? kHotkeyAlt : 0u);
}

void OnReShadePresent(reshade::api::effect_runtime* runtime) {
  if (hotkey_capture >= 0 && GetTickCount64() - hotkey_capture_tick > 200u) hotkey_capture = -1;
  if (hotkey_capture_done) {
    hotkey_capture_done = false;
    return;
  }
  if (hotkey_capture >= 0 || GetTickCount64() - menu::text_input_tick < 200u) return;
  const uint32_t modifiers = HeldModifiers(runtime);
  for (int preset = 0; preset < static_cast<int>(preset_hotkeys.size()); ++preset) {
    const uint32_t hotkey = preset_hotkeys[preset];
    if (hotkey != 0u && (hotkey & ~0xFFu) == modifiers && runtime->is_key_pressed(hotkey & 0xFFu)) {
      SwitchPreset(preset);
      return;
    }
  }
}

// Text fields anywhere in the ReShade overlay (its own search, other add-ons) keep the hotkeys quiet.
void OnReShadeOverlay(reshade::api::effect_runtime*) {
  if (ImGui::GetIO().WantTextInput) menu::text_input_tick = GetTickCount64();
}

void DrawPresetHotkeys(reshade::api::effect_runtime* runtime) {
  ImGui::SeparatorText("Preset Hotkeys");
  hotkey_capture_tick = GetTickCount64();
  if (hotkey_capture >= 0) {
    // First key pressed that isn't a modifier or a mouse button. Escape cancels (ReShade also closes
    // its overlay on Escape, so the Cancel button is the way to stay in the menu).
    for (uint32_t key = 0x08u; key <= 0xFEu; ++key) {
      if ((key >= VK_SHIFT && key <= VK_MENU) || (key >= VK_LSHIFT && key <= VK_RMENU) || key == VK_LWIN || key == VK_RWIN) {
        continue;
      }
      if (!runtime->is_key_pressed(key)) continue;
      if (key != VK_ESCAPE) {
        preset_hotkeys[hotkey_capture] = key | HeldModifiers(runtime);
        reshade::set_config_value(nullptr, renodx::utils::settings::global_name.c_str(),
                                  ("PresetHotkey" + std::to_string(hotkey_capture)).c_str(), preset_hotkeys[hotkey_capture]);
      }
      hotkey_capture = -1;
      hotkey_capture_done = true;
      break;
    }
  }
  static constexpr std::array<const char*, 4> kPresetNames = {"Off", "Preset 1", "Preset 2", "Preset 3"};
  for (int preset = 0; preset < static_cast<int>(preset_hotkeys.size()); ++preset) {
    ImGui::PushID(preset);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(kPresetNames[preset]);
    ImGui::SameLine(ImGui::GetFontSize() * 6.f);
    const bool capturing = hotkey_capture == preset;
    if (ImGui::Button((capturing ? "Press a key..." : HotkeyName(preset_hotkeys[preset]).c_str()),
                      ImVec2(ImGui::GetFontSize() * 14.f, 0.f))) {
      hotkey_capture = capturing ? -1 : preset;
    }
    if (ImGui::IsItemHovered()) {
      ImGui::SetTooltip("Click, then press a key (Ctrl, Shift and Alt can be held with it).\n"
                        "The game sees the key too: prefer combinations like Ctrl + F1.");
    }
    if (capturing) {
      ImGui::SameLine();
      if (ImGui::Button("Cancel")) hotkey_capture = -1;
    } else if (preset_hotkeys[preset] != 0u) {
      ImGui::SameLine();
      if (ImGui::Button("Clear")) {
        preset_hotkeys[preset] = 0u;
        reshade::set_config_value(nullptr, renodx::utils::settings::global_name.c_str(),
                                  ("PresetHotkey" + std::to_string(preset)).c_str(), 0u);
      }
    }
    ImGui::PopID();
  }
  ImGui::Spacing();
}

// Info page of the menu: what a bug report needs. Each value can be clicked to copy it, or all at once.
void DrawInfo(reshade::api::effect_runtime* runtime) {
  std::vector<std::pair<std::string, std::string>> rows;
  auto* device = runtime->get_device();
  std::array<char, 256> gpu = {};
  if (device->get_property(reshade::api::device_properties::description, gpu.data())) {
    gpu.back() = '\0';
    rows.emplace_back("GPU", gpu.data());
  }
  uint32_t vendor = 0u;
  uint32_t driver = 0u;
  device->get_property(reshade::api::device_properties::vendor_id, &vendor);
  if (vendor == 0x10DEu && device->get_property(reshade::api::device_properties::driver_version, &driver) && driver != 0u) {
    rows.emplace_back("NVIDIA driver", std::to_string(driver / 100u) + "." + (driver % 100u < 10u ? "0" : "") + std::to_string(driver % 100u));
  }
  uint32_t width = 0u;
  uint32_t height = 0u;
  runtime->get_screenshot_width_and_height(&width, &height);
  rows.emplace_back("Resolution", std::to_string(width) + " x " + std::to_string(height));
  rows.emplace_back("Display", (user_settings::IsHdrDisplay() ? "HDR (Windows HDR on)" : "SDR (Windows HDR off)"));
  std::string output = (use_hdr10 ? "HDR10" : "scRGB");
  if (user_settings::output_mode_setting->GetValue() != user_settings::active_output_mode) {
    output += " (restart pending)";
  }
  rows.emplace_back("Output", output);
  const auto* tone_mapper = renodx::utils::settings::FindSetting("ToneMapType");
  const int tone_mapper_index = std::clamp(static_cast<int>(shader_injection.tone_map_type), 0, static_cast<int>(tone_mapper->labels.size()) - 1);
  rows.emplace_back("Tone mapper", tone_mapper->labels[tone_mapper_index]);
  // The values the shaders use (80 each on an SDR display), not only what the sliders show.
  rows.emplace_back("Brightness in use (nits)",
                    "peak " + std::to_string(static_cast<int>(shader_injection.peak_white_nits))
                        + ", game " + std::to_string(static_cast<int>(shader_injection.diffuse_white_nits))
                        + ", UI " + std::to_string(static_cast<int>(shader_injection.graphics_white_nits)));
  rows.emplace_back("RenoDX FFXIV", menu::LoadedVersion(addon_module));
  rows.emplace_back("ReShade", menu::LoadedVersion(reshade::internal::get_reshade_module_handle()));
  rows.emplace_back("Dalamud", menu::LoadedVersion(GetModuleHandleW(L"Dalamud.Boot.dll")));
  rows.emplace_back("DLSS", menu::LoadedVersion(GetModuleHandleW(L"nvngx_dlss.dll")));

  ImGui::SeparatorText("Your Setup");
  if (ImGui::BeginTable("info", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg | ImGuiTableFlags_NoSavedSettings)) {
    ImGui::TableSetupColumn("Property", ImGuiTableColumnFlags_WidthStretch, 0.4f);
    ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 0.6f);
    for (const auto& [label, value] : rows) {
      menu::InfoRow(label.c_str(), value);
    }
    ImGui::EndTable();
  }
  if (ImGui::Button("Copy all (for bug reports)")) {
    std::string text;
    for (const auto& [label, value] : rows) {
      text += label + ": " + value + "\n";
    }
    ImGui::SetClipboardText(text.c_str());
  }
  ImGui::Spacing();
  DrawPresetHotkeys(runtime);
}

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
  static uint32_t frame = 0u;
  shader_injection.custom_frame_index = static_cast<float>(++frame % 64u);
  // Captured again each frame by the AO temporal pass (before the tone map). Without it (game AO
  // off, some cutscenes) the old views would stay, the game may reuse those textures.
  motion_blur_inputs = {};
  light_gbuffers = {};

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
      addon_module = h_module;

      if (!initialized) {
        menu::Configure(&user_settings::settings);
        menu::draw_info = &DrawInfo;
        renodx::mods::shader::force_pipeline_cloning = true;
        renodx::mods::shader::expected_constant_buffer_space = 50;
        renodx::mods::shader::expected_constant_buffer_index = 13;
        renodx::mods::shader::allow_multiple_push_constants = true;

        // Output mode is read once at startup (swap chain format can't change live).
        renodx::utils::settings::LoadSetting(renodx::utils::settings::global_name, user_settings::output_mode_setting);
        user_settings::active_output_mode = user_settings::output_mode_setting->GetValue();
        use_hdr10 = user_settings::active_output_mode >= 0.5f;
        shader_injection.swap_chain_output_preset = use_hdr10 ? 1.f : 2.f;

        renodx::mods::swapchain::SetUseHDR10(use_hdr10);
        renodx::mods::swapchain::use_resize_buffer = false;
        if (use_hdr10) {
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
            .use_resource_view_cloning = use_hdr10,
            .usage_include = reshade::api::resource_usage::render_target,
        });
        renodx::mods::swapchain::resource_upgrade_infos.push_back({
            .old_format = reshade::api::format::b8g8r8a8_unorm,
            .new_format = reshade::api::format::r16g16b16a16_float,
            .use_resource_view_cloning = use_hdr10,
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
  renodx::utils::settings::Use(fdw_reason, &user_settings::settings, &user_settings::OnPresetOff, &OnPresetChanged);
  menu::Use(fdw_reason);
  if (fdw_reason == DLL_PROCESS_ATTACH && user_settings::remember_preset != 0.f) {
    int selected_preset = 1;
    reshade::get_config_value(nullptr, renodx::utils::settings::global_name.c_str(), "SelectedPreset", selected_preset);
    renodx::utils::settings::preset_index = std::clamp(selected_preset, 0, 3);
    if (renodx::utils::settings::preset_index == 0) {
      user_settings::OnPresetOff();
    } else if (renodx::utils::settings::preset_index != 1) {
      renodx::utils::settings::LoadSettings(renodx::utils::settings::GetCurrentPresetName());
    }
  } else if (fdw_reason == DLL_PROCESS_ATTACH) {
    // Off: the game starts on preset 1; stored as well, so turning the option on later doesn't
    // bring back a preset from an older session.
    reshade::set_config_value(nullptr, renodx::utils::settings::global_name.c_str(), "SelectedPreset",
                              renodx::utils::settings::preset_index);
  }
  if (fdw_reason == DLL_PROCESS_ATTACH) {
    user_settings::ApplyDerivedSettings();
    for (size_t preset = 0; preset < preset_hotkeys.size(); ++preset) {
      reshade::get_config_value(nullptr, renodx::utils::settings::global_name.c_str(),
                                ("PresetHotkey" + std::to_string(preset)).c_str(), preset_hotkeys[preset]);
    }
    reshade::register_event<reshade::addon_event::reshade_present>(OnReShadePresent);
    reshade::register_event<reshade::addon_event::reshade_overlay>(OnReShadeOverlay);
  } else if (fdw_reason == DLL_PROCESS_DETACH) {
    reshade::unregister_event<reshade::addon_event::reshade_present>(OnReShadePresent);
    reshade::unregister_event<reshade::addon_event::reshade_overlay>(OnReShadeOverlay);
  }
  renodx::mods::swapchain::Use(fdw_reason, &shader_injection);

  if (fdw_reason == DLL_PROCESS_ATTACH) {
    reshade::register_event<reshade::addon_event::present>(OnPresentAlways);
  } else if (fdw_reason == DLL_PROCESS_DETACH) {
    reshade::unregister_event<reshade::addon_event::present>(OnPresentAlways);
  }

  if (!use_hdr10) {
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
    for (const auto& [crc32, code] : point_lights::kShaders) {
      custom_shaders[crc32] = renodx::mods::shader::CustomShader{
          .crc32 = crc32,
          .code = code,
          .on_replace = &OnPointLightReplace,
          .on_draw = &OnPointLightDraw,
      };
    }
    for (const auto& sun : point_lights::kSuns) {
      custom_shaders[sun.crc32] = renodx::mods::shader::CustomShader{
          .crc32 = sun.crc32,
          .code = sun.code,
          .on_draw = (sun.gbuffer1_slot == 3u ? &OnSunLightDraw<3u> : &OnSunLightDraw<5u>),
      };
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
    reshade::register_event<reshade::addon_event::destroy_resource_view>(OnDestroyResourceViewLights);
  } else if (fdw_reason == DLL_PROCESS_DETACH) {
    reshade::unregister_event<reshade::addon_event::destroy_resource_view>(OnDestroyResourceViewLights);
  }
  renodx::mods::shader::Use(fdw_reason, custom_shaders, &shader_injection);
  ao_full::Use(fdw_reason, &shader_injection);
  composite::Use(fdw_reason);
  fog::Use(fdw_reason, &shader_injection);
  scene_color::Use(fdw_reason, &shader_injection);
  scene_finish::Use(fdw_reason, &shader_injection);
  previous_positions::Use(fdw_reason, &shader_injection);
  gi::Use(fdw_reason, &shader_injection);
  ssr::Use(fdw_reason, &shader_injection);
  motion_blur::Use(fdw_reason, &shader_injection);
  sky_occlusion::Use(fdw_reason, &shader_injection);
  bloom::Use(fdw_reason, &shader_injection);
  pupils::Use(fdw_reason, &shader_injection);
  renodx::utils::random::Use(fdw_reason, {&shader_injection.custom_random});

  if (fdw_reason == DLL_PROCESS_ATTACH) {
    reshade::register_event<reshade::addon_event::destroy_resource>(OnDestroyResource);
    reshade::register_event<reshade::addon_event::destroy_device>(OnDestroyDeviceAoDebug);
    reshade::register_event<reshade::addon_event::draw_indexed>(OnDrawIndexedLetterbox);
  } else if (fdw_reason == DLL_PROCESS_DETACH) {
    reshade::unregister_event<reshade::addon_event::destroy_resource>(OnDestroyResource);
    reshade::unregister_event<reshade::addon_event::destroy_device>(OnDestroyDeviceAoDebug);
    reshade::unregister_event<reshade::addon_event::draw_indexed>(OnDrawIndexedLetterbox);
  }

  return TRUE;
}
