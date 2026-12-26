/*
 * The light pre-pass lights the mod replaces (point_lights.hpp: diffuse BRDF, contact shadows, sky
 * occlusion) and the material G-buffers they need (not all of them bind them): captured at the sun
 * draw, which comes first in the light pre-pass, and pushed to t20/t21. Every sun variant captures
 * (the shadowless ones from point_lights::kSuns bind them at t3 or t5); kGBuffer1Slot is its
 * G-buffer 1 register (G-buffer 2 follows). Dropped at present: stale views would show whatever the
 * game reuses those textures for.
 */

#pragma once

#include <Windows.h>

#include <cstdint>

#include <include/reshade.hpp>

#include "../../utils/state.hpp"
#include "./shared.h"
#include "./sky_occlusion.hpp"

namespace light_prepass {

inline ShaderInjectData* injection = nullptr;

struct GBuffers {
  reshade::api::resource_view gbuffer1 = {0u};
  reshade::api::resource_view gbuffer2 = {0u};
};
inline GBuffers gbuffers;

template <uint32_t kGBuffer1Slot>
bool OnSunLightDraw(reshade::api::command_list* cmd_list) {
  gbuffers.gbuffer1 = renodx::utils::state::GetBoundResourceView(
      cmd_list, reshade::api::shader_stage::pixel, reshade::api::descriptor_type::shader_resource_view, kGBuffer1Slot);
  gbuffers.gbuffer2 = renodx::utils::state::GetBoundResourceView(
      cmd_list, reshade::api::shader_stage::pixel, reshade::api::descriptor_type::shader_resource_view, kGBuffer1Slot + 1u);
  return true;
}

// Also replaced while the sky occlusion is on: the generated lights read the AO without it (.y).
inline bool OnPointLightReplace(reshade::api::command_list*) {
  return injection->custom_brdf_diffuse != 0.f
         || injection->custom_point_light_specular != 1.f
         || (injection->custom_sss != 0.f && injection->custom_sss_point_lights != 0.f
             && injection->custom_sss_strength > 0.f)
         || sky_occlusion::Enabled();
}

inline bool OnPointLightDraw(reshade::api::command_list* cmd_list) {
  if (injection->custom_brdf_diffuse == 0.f && injection->custom_point_light_specular >= 1.f) return true;
  // Always bind both slots: without captured G-buffers they are cleared (the shader then stays
  // vanilla), otherwise the bloom pyramid or the motion blur inputs could still be bound there.
  const bool ready = gbuffers.gbuffer1.handle != 0u && gbuffers.gbuffer2.handle != 0u;
  reshade::api::resource_view views[2] = {ready ? gbuffers.gbuffer1 : reshade::api::resource_view{0u},
                                          ready ? gbuffers.gbuffer2 : reshade::api::resource_view{0u}};
  cmd_list->push_descriptors(
      reshade::api::shader_stage::pixel, reshade::api::pipeline_layout{0u}, 0,
      reshade::api::descriptor_table_update{{}, 20, 0, 2, reshade::api::descriptor_type::texture_shader_resource_view, views});
  return true;
}

inline void OnDestroyResourceView(reshade::api::device*, reshade::api::resource_view view) {
  if (view.handle == gbuffers.gbuffer1.handle) gbuffers.gbuffer1 = {0u};
  if (view.handle == gbuffers.gbuffer2.handle) gbuffers.gbuffer2 = {0u};
}

inline void OnPresent(reshade::api::command_queue*, reshade::api::swapchain*, const reshade::api::rect*,
                      const reshade::api::rect*, uint32_t, const reshade::api::rect*) {
  gbuffers = {};
}

inline void Use(DWORD fdw_reason, ShaderInjectData* data) {
  switch (fdw_reason) {
    case DLL_PROCESS_ATTACH:
      injection = data;
      reshade::register_event<reshade::addon_event::destroy_resource_view>(OnDestroyResourceView);
      reshade::register_event<reshade::addon_event::present>(OnPresent);
      break;
    case DLL_PROCESS_DETACH:
      reshade::unregister_event<reshade::addon_event::destroy_resource_view>(OnDestroyResourceView);
      reshade::unregister_event<reshade::addon_event::present>(OnPresent);
      break;
  }
}

}  // namespace light_prepass
