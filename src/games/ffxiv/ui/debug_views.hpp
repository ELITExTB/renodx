/*
 * Debug views of the AO, the GI and the rain puddles (their Debug View settings) in the tone map pass
 * and the grading pass: AO at t10, GI at t11, puddle mask at t12. The AO view is the mod's full res AO
 * when it is active, else the game's AO texture (u5 of its main pass; after its two denoise passes it
 * holds the final, spatially denoised AO), captured at the main pass. The tone map always runs, the
 * grading pass is skipped in some areas (housing, gpose, some open world zones); where it runs it
 * shows the same views again on top of the tone map's.
 */

#pragma once

#include <Windows.h>

#include <cstdint>

#include <include/reshade.hpp>

#include "../../../utils/state.hpp"
#include "../ao/ao_full.hpp"
#include "../lighting/gi.hpp"
#include "../materials/puddles.hpp"
#include "../shared.h"

namespace debug_views {

inline ShaderInjectData* injection = nullptr;

struct GameAo {
  reshade::api::resource resource = {0u};
  reshade::api::resource_view srv = {0u};
};
inline GameAo game_ao;

inline void ReleaseGameAo(reshade::api::device* device) {
  if (game_ao.srv.handle != 0u) device->destroy_resource_view(game_ao.srv);
  game_ao = {};
}

// At the game's AO main pass, while the debug view shows the AO.
inline void CaptureGameAo(reshade::api::command_list* cmd_list) {
  auto uav = renodx::utils::state::GetBoundResourceView(
      cmd_list, reshade::api::shader_stage::compute, reshade::api::descriptor_type::unordered_access_view, 5u);
  if (uav.handle == 0u) return;
  auto* device = cmd_list->get_device();
  auto resource = device->get_resource_from_view(uav);
  if (resource.handle == 0u) return;
  if (resource.handle == game_ao.resource.handle && game_ao.srv.handle != 0u) return;

  ReleaseGameAo(device);
  auto desc = device->get_resource_desc(resource);
  reshade::api::resource_view srv = {0u};
  if (device->create_resource_view(
          resource, reshade::api::resource_usage::shader_resource,
          reshade::api::resource_view_desc(reshade::api::format_to_default_typed(desc.texture.format)), &srv)) {
    game_ao.resource = resource;
    game_ao.srv = srv;
  }
}

inline void PushView(reshade::api::command_list* cmd_list, uint32_t slot, reshade::api::resource_view view) {
  cmd_list->push_descriptors(
      reshade::api::shader_stage::pixel, reshade::api::pipeline_layout{0u}, 0,
      reshade::api::descriptor_table_update{{}, slot, 0, 1, reshade::api::descriptor_type::texture_shader_resource_view, &view});
}

inline reshade::api::resource_view AoView() {
  if (injection->custom_ao_debug == 2.f) {
    return (ao_full::BentNormalsActive() ? ao_full::BentNormalView() : reshade::api::resource_view{0u});
  }
  if (ao_full::Active()) return ao_full::ResultView();
  return game_ao.srv;
}

inline bool OnDraw(reshade::api::command_list* cmd_list) {
  if (injection->custom_ao_debug != 0.f) {
    // Always bind t10 (including null when unavailable, e.g. Bent Normals on Vanilla/Half AO) so
    // an unrelated SRV left on t10 can never leak into the debug display.
    PushView(cmd_list, 10u, AoView());
  }
  if (injection->custom_gi_debug != 0.f) {
    PushView(cmd_list, 11u, gi::DebugView());
  }
  if (injection->custom_puddle_debug != 0.f) {
    PushView(cmd_list, 12u, puddles::DebugView());
  }
  return true;
}

inline void OnDrawn(reshade::api::command_list* cmd_list) {
  if (injection->custom_ao_debug != 0.f) {
    PushView(cmd_list, 10u, {0u});
  }
  if (injection->custom_gi_debug != 0.f) {
    PushView(cmd_list, 11u, {0u});
  }
  if (injection->custom_puddle_debug != 0.f) {
    PushView(cmd_list, 12u, {0u});
  }
}

inline void OnDestroyResource(reshade::api::device* device, reshade::api::resource resource) {
  if (resource.handle != 0u && resource.handle == game_ao.resource.handle) ReleaseGameAo(device);
}

inline void OnDestroyDevice(reshade::api::device* device) {
  ReleaseGameAo(device);
}

inline void Use(DWORD fdw_reason, ShaderInjectData* data) {
  switch (fdw_reason) {
    case DLL_PROCESS_ATTACH:
      injection = data;
      reshade::register_event<reshade::addon_event::destroy_resource>(OnDestroyResource);
      reshade::register_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      break;
    case DLL_PROCESS_DETACH:
      reshade::unregister_event<reshade::addon_event::destroy_resource>(OnDestroyResource);
      reshade::unregister_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      break;
  }
}

}  // namespace debug_views
