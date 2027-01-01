/*
 * The light pre-pass lights the mod replaces (external renodx\ffxiv-point-lights.pak for local
 * lights, embedded point_lights::kSuns for the 8 shadowless sun variants) and the material
 * G-buffers they need (not all of them bind them): captured at the sun draw, which comes first in
 * the light pre-pass, and pushed to t20/t21. Every sun variant captures (the shadowless ones from
 * point_lights::kSuns bind them at t3 or t5); kGBuffer1Slot is its G-buffer 1 register (G-buffer 2
 * follows). Dropped at present: stale views would show whatever the game reuses those textures for.
 */

#pragma once

#include <Windows.h>

#include <cstdint>
#include <string>
#include <utility>

#include <include/reshade.hpp>

#include "../../../utils/state.hpp"
#include "../core/shader_pack.hpp"
#include "../shared.h"
#include "../ao/sky_occlusion.hpp"

namespace light_prepass {

inline constexpr uint32_t kFlagSamplesAo = 1u;  // the game's shader reads the AO, the pack's the one without sky (.y)

inline ShaderInjectData* injection = nullptr;
inline shader_pack::Pack point_light_pack;

struct GBuffers {
  reshade::api::resource_view gbuffer1 = {0u};
  reshade::api::resource_view gbuffer2 = {0u};
};
inline GBuffers gbuffers;

inline const std::string& PackStatusText() {
  return point_light_pack.StatusText();
}

inline void UnloadPack(std::string status_text = "not installed (sun only)") {
  sky_occlusion::point_light_pack_loaded = false;
  shader_pack::Unload(&point_light_pack, std::move(status_text));
}

inline void LoadPack(HMODULE addon_module) {
  sky_occlusion::point_light_pack_loaded = false;
  shader_pack::Load(&point_light_pack, addon_module, L"ffxiv-point-lights.pak", "ffxiv-point-lights.pak",
                    shader_pack::POINT_LIGHTS_PACK, kFlagSamplesAo, "sun only");
}

template <uint32_t kGBuffer1Slot>
bool OnSunLightDraw(reshade::api::command_list* cmd_list) {
  gbuffers.gbuffer1 = renodx::utils::state::GetBoundResourceView(
      cmd_list, reshade::api::shader_stage::pixel, reshade::api::descriptor_type::shader_resource_view, kGBuffer1Slot);
  gbuffers.gbuffer2 = renodx::utils::state::GetBoundResourceView(
      cmd_list, reshade::api::shader_stage::pixel, reshade::api::descriptor_type::shader_resource_view, kGBuffer1Slot + 1u);
  return true;
}

// The ones that read the AO are also replaced while the sky occlusion is on (they read it without).
template <bool kSamplesAo>
bool OnPointLightReplace(reshade::api::command_list*) {
  return injection->custom_brdf_diffuse != 0.f
         || injection->custom_point_light_specular != 1.f
         || (injection->custom_sss != 0.f && injection->custom_sss_point_lights != 0.f
             && injection->custom_sss_strength > 0.f)
         || (kSamplesAo && sky_occlusion::Enabled());
}

inline bool OnPointLightDraw(reshade::api::command_list* cmd_list) {
  if (injection->custom_brdf_diffuse == 0.f && injection->custom_point_light_specular >= 1.f) return true;
  // Bind each captured G-buffer slot independently (cleared when missing, so the bloom pyramid or
  // motion blur inputs aren't left bound there, while a missing G-buffer 2 still leaves G-buffer 1
  // available for metallic/roughness specular protection).
  reshade::api::resource_view views[2] = {gbuffers.gbuffer1, gbuffers.gbuffer2};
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
