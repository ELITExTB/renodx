/*
 * Bloom pyramid for the FFXIV Dawntrail benchmark (ported from the FFXIV mod).
 *
 * The benchmark's bloom: bright pass 0x830999CB (half res scene -> quarter res; unlike the game's
 * 0xD31DE90F without its own sqrt encode) -> blur 0xBF06786C -> downsample 0xB0CE42B9 -> blur
 * 0xBF06786C, 0x5E42F039 x2 (eighth res) -> merge 0x1E38C801 (quarter res) -> scale 0x5A8C9B6B
 * (half res) -> composite 0xB0CE42B9 (into the full res scene).
 * Only two levels, blurred in the encoded space, so the glow is short and soft edged.
 *
 * Pyramid mode keeps the game's bright pass (threshold, knee) and merge (strength, saturation,
 * the game's weights) and replaces the levels in between: behind the bright pass, six levels
 * down (13 tap) and back up (tent, blended by the radius setting), written at the bright pass
 * resolution (levels only, the unblurred bright pass is not part of the glow). Like the game's
 * blur it works on the bright pass output as it is (in the game sqrt encoded: blurred in linear
 * light thin lights came out several times brighter). The merge samples the result at t20.
 */

#pragma once

#include <algorithm>
#include <cstdint>

#include <include/reshade.hpp>

#include "../../utils/state.hpp"
#include "./ao_full.hpp"
#include "./shared.h"

namespace bloom {

struct State {
  reshade::api::device* device = nullptr;  // owner of the pipelines, see ao_full::State
  reshade::api::pipeline downsample = {0u};
  reshade::api::pipeline upsample = {0u};
  reshade::api::pipeline upsample_final = {0u};
  reshade::api::sampler linear_clamp = {0u};

  // The bright pass render target (the game's) and the mod's view of it.
  reshade::api::resource source = {0u};
  reshade::api::resource_view source_srv = {0u};

  // Own textures: levels down from half the bright pass resolution, the same levels on the way
  // up (the coarsest one is only in `down`), and the result at the bright pass resolution.
  uint32_t width = 0u;
  uint32_t height = 0u;
  ao_full::Pyramid down;
  ao_full::Pyramid up;
  ao_full::Texture result;

  bool result_ready = false;
};

inline State state;
inline ShaderInjectData* injection = nullptr;

inline constexpr uint32_t kSamplerSlot = 15u;

inline bool Enabled() {
  return injection != nullptr && injection->custom_bloom_mode != 0.f;
}

inline void DestroyTextures(reshade::api::device* device) {
  ao_full::DestroyPyramid(device, state.down);
  ao_full::DestroyPyramid(device, state.up);
  ao_full::DestroyTexture(device, state.result);
  state.width = 0u;
  state.height = 0u;
  state.result_ready = false;
}

inline void ForgetSource(reshade::api::device* device) {
  if (state.source_srv.handle != 0u) device->destroy_resource_view(state.source_srv);
  state.source_srv = {0u};
  state.source = {0u};
}

inline void OnInitDevice(reshade::api::device* device) {
  if (device->get_api() != reshade::api::device_api::d3d11 || state.device != nullptr) return;
  state.device = device;
  state.downsample = ao_full::CreateComputePipeline(device, __bloom_downsample);
  state.upsample = ao_full::CreateComputePipeline(device, __bloom_upsample);
  state.upsample_final = ao_full::CreateComputePipeline(device, __bloom_upsample_final);
  device->create_sampler(reshade::api::sampler_desc{}, &state.linear_clamp);  // default: linear, clamp
}

inline void OnDestroyDevice(reshade::api::device* device) {
  if (device != state.device) return;
  DestroyTextures(device);
  ForgetSource(device);
  for (auto* pipeline : {&state.downsample, &state.upsample, &state.upsample_final}) {
    if (pipeline->handle != 0u) device->destroy_pipeline(*pipeline);
  }
  if (state.linear_clamp.handle != 0u) device->destroy_sampler(state.linear_clamp);
  state = {};
}

// Behind the bright pass: its render target is the pyramid's source. Runs the whole pyramid.
inline void OnBrightPassDrawn(reshade::api::command_list* cmd_list) {
  state.result_ready = false;
  if (!Enabled()) return;
  if (state.downsample.handle == 0u || state.upsample.handle == 0u
      || state.upsample_final.handle == 0u || state.linear_clamp.handle == 0u
      || ao_full::state.constants_layout.handle == 0u) {
    return;
  }

  auto* device = cmd_list->get_device();
  auto render_target = renodx::utils::state::GetRenderTarget(cmd_list, 0u);
  if (render_target.handle == 0u) return;
  auto source = device->get_resource_from_view(render_target);
  if (source.handle == 0u) return;
  auto source_desc = device->get_resource_desc(source);
  if (source.handle != state.source.handle) {
    ForgetSource(device);
    if (!device->create_resource_view(source, reshade::api::resource_usage::shader_resource,
                                      reshade::api::resource_view_desc(reshade::api::format_to_default_typed(source_desc.texture.format)), &state.source_srv)) {
      state.source_srv = {0u};
      return;
    }
    state.source = source;
  }

  const uint32_t width = source_desc.texture.width;
  const uint32_t height = source_desc.texture.height;
  const uint32_t level_width = std::max(width / 2u, 1u);
  const uint32_t level_height = std::max(height / 2u, 1u);
  if (width != state.width || height != state.height || state.result.resource.handle == 0u) {
    DestroyTextures(device);
    const auto format = reshade::api::format::r16g16b16a16_float;
    if (!ao_full::CreatePyramid(device, level_width, level_height, format, state.down)
        || !ao_full::CreatePyramid(device, level_width, level_height, format, state.up)
        || !ao_full::CreateTexture(device, width, height, format, state.result)) {
      DestroyTextures(device);
      return;
    }
    state.width = width;
    state.height = height;
  }

  // The render target is still bound: unbind it, D3D11 drops an SRV bind of a bound target.
  cmd_list->bind_render_targets_and_depth_stencil(0, nullptr);
  const auto saved_uavs = ao_full::SaveUavs(cmd_list);
  cmd_list->push_descriptors(
      reshade::api::shader_stage::compute, reshade::api::pipeline_layout{0u}, 0,
      reshade::api::descriptor_table_update{{}, kSamplerSlot, 0, 1, reshade::api::descriptor_type::sampler,
                                            &state.linear_clamp});

  auto level_size = [](uint32_t size, uint32_t level) { return std::max(size >> level, 1u); };

  for (uint32_t level = 0; level < ao_full::kPyramidMips; ++level) {
    // UAV first: D3D11 drops an SRV bind of a subresource still bound as UAV.
    ao_full::PushUavs(cmd_list, 0, {state.down.mip_uav[level]});
    ao_full::PushSrvs(cmd_list, 20, {(level == 0u ? state.source_srv : state.down.mip_srv[level - 1u])});
    ao_full::Dispatch(cmd_list, state.downsample,
                      level_size(level_width, level), level_size(level_height, level));
  }

  for (uint32_t level = ao_full::kPyramidMips - 1u; level-- > 0u;) {
    const auto coarser = (level == ao_full::kPyramidMips - 2u ? state.down.mip_srv[level + 1u] : state.up.mip_srv[level + 1u]);
    ao_full::PushUavs(cmd_list, 0, {state.up.mip_uav[level]});
    ao_full::PushSrvs(cmd_list, 20, {coarser, state.down.mip_srv[level]});
    ao_full::Dispatch(cmd_list, state.upsample, level_size(level_width, level), level_size(level_height, level));
  }

  ao_full::PushUavs(cmd_list, 0, {state.result.uav});
  ao_full::PushSrvs(cmd_list, 20, {state.up.mip_srv[0]});
  ao_full::Dispatch(cmd_list, state.upsample_final, width, height);

  ao_full::PushSrvs(cmd_list, 20, {{0u}, {0u}});  // t20, t21
  ao_full::RestoreUavs(cmd_list, saved_uavs);
  state.result_ready = true;
}

inline void PushMergeView(reshade::api::command_list* cmd_list, reshade::api::resource_view view) {
  cmd_list->push_descriptors(
      reshade::api::shader_stage::pixel, reshade::api::pipeline_layout{0u}, 0,
      reshade::api::descriptor_table_update{{}, 20, 0, 1, reshade::api::descriptor_type::texture_shader_resource_view, &view});
}

// Before the merge: t20 is the pyramid's result, or null (the shader then uses the game's levels).
inline bool OnMergeDraw(reshade::api::command_list* cmd_list) {
  PushMergeView(cmd_list, (Enabled() && state.result_ready ? state.result.srv : reshade::api::resource_view{0u}));
  return true;
}

// Behind the merge: unbinds the result, the next frame writes it as a compute UAV.
inline void OnMergeDrawn(reshade::api::command_list* cmd_list) {
  PushMergeView(cmd_list, {0u});
}

inline void OnPresent(reshade::api::command_queue*, reshade::api::swapchain*, const reshade::api::rect*,
                      const reshade::api::rect*, uint32_t, const reshade::api::rect*) {
  state.result_ready = false;
}

inline void OnDestroyResource(reshade::api::device* device, reshade::api::resource resource) {
  if (resource.handle != 0u && resource.handle == state.source.handle) ForgetSource(device);
}

inline void Use(DWORD fdw_reason, ShaderInjectData* data) {
  switch (fdw_reason) {
    case DLL_PROCESS_ATTACH:
      injection = data;
      reshade::register_event<reshade::addon_event::init_device>(OnInitDevice);
      reshade::register_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      reshade::register_event<reshade::addon_event::present>(OnPresent);
      reshade::register_event<reshade::addon_event::destroy_resource>(OnDestroyResource);
      break;
    case DLL_PROCESS_DETACH:
      reshade::unregister_event<reshade::addon_event::init_device>(OnInitDevice);
      reshade::unregister_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      reshade::unregister_event<reshade::addon_event::present>(OnPresent);
      reshade::unregister_event<reshade::addon_event::destroy_resource>(OnDestroyResource);
      break;
  }
}

}  // namespace bloom
