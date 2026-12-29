/*
 * External compressed material shader pack (renodx\ffxiv-materials.pak next to the add-on).
 *
 * Loads ~4,000 character/object pixel shaders via shader_pack.hpp and binds the full-res bent
 * normal texture at PS t24 (max native material slot is t22) whenever bent normals or specular
 * occlusion can read it. When the pack is absent or invalid the mod runs on the world composite.
 */

#pragma once

#include <Windows.h>

#include <cstdint>
#include <string>
#include <utility>

#include <include/reshade.hpp>

#include "../ao/ao_full.hpp"
#include "./pupils.hpp"
#include "../core/shader_pack.hpp"
#include "../shared.h"

namespace material_pack {

inline constexpr uint32_t kBentNormalSlot = 24u;  // highest native material PS SRV slot is t22
inline constexpr uint32_t kFlagIris = 1u;
inline constexpr uint32_t kFlagMultiBounce = 2u;
inline constexpr uint32_t kKnownFlagsMask = kFlagIris | kFlagMultiBounce;

inline shader_pack::Pack pack;
inline ShaderInjectData* injection = nullptr;

inline bool Loaded() {
  return pack.Loaded();
}

inline const std::string& StatusText() {
  return pack.StatusText();
}

inline void Unload(std::string status_text = "not installed (world only)") {
  shader_pack::Unload(&pack, std::move(status_text));
  injection = nullptr;
}

inline void Load(HMODULE addon_module, ShaderInjectData* data) {
  injection = data;
  shader_pack::Load(&pack, addon_module, L"ffxiv-materials.pak", "ffxiv-materials.pak",
                    shader_pack::kTypeMaterials, kKnownFlagsMask, "world only");
}

template <bool kIsIris, bool kHasMultiBounce>
inline bool OnReplace(reshade::api::command_list*) {
  if (injection == nullptr) return false;
  if constexpr (kIsIris) {
    if (pupils::Enabled()) return true;
  }
  if constexpr (kHasMultiBounce) {
    if (injection->custom_ao_multi_bounce > 0.f) return true;
  }
  return ao_full::BentNormalsActive()
         && (injection->custom_ao_bent_normals > 0.f || injection->custom_ao_specular_occlusion > 0.f);
}

inline thread_local bool bound_bent_slot = false;

template <bool kIsIris, bool kHasMultiBounce>
inline bool OnDraw(reshade::api::command_list* cmd_list) {
  bound_bent_slot = false;
  if (!OnReplace<kIsIris, kHasMultiBounce>(cmd_list)) return true;
  // Whenever the replacement shader will run and its HLSL LoadBentNormal check can touch t24,
  // explicitly bind MaterialBentNormalView (which yields null when bent normals are inactive or
  // RT0 size mismatches) so no stale foreign SRV on t24 can ever be sampled.
  const bool shader_reads_bent =
      injection->custom_ao_bent_normals > 0.f || injection->custom_ao_specular_occlusion > 0.f;
  if (!shader_reads_bent) return true;
  const auto view = ao_full::MaterialBentNormalView(cmd_list);
  cmd_list->push_descriptors(
      reshade::api::shader_stage::pixel, reshade::api::pipeline_layout{0u}, 0,
      reshade::api::descriptor_table_update{{}, kBentNormalSlot, 0, 1,
                                            reshade::api::descriptor_type::texture_shader_resource_view, &view});
  bound_bent_slot = true;
  return true;
}

inline void OnDrawn(reshade::api::command_list* cmd_list) {
  if (!bound_bent_slot) return;
  bound_bent_slot = false;
  const reshade::api::resource_view null_view = {0u};
  cmd_list->push_descriptors(
      reshade::api::shader_stage::pixel, reshade::api::pipeline_layout{0u}, 0,
      reshade::api::descriptor_table_update{{}, kBentNormalSlot, 0, 1,
                                            reshade::api::descriptor_type::texture_shader_resource_view, &null_view});
}

}  // namespace material_pack
