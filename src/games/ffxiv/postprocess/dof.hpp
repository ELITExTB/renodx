/*
 * Bokeh depth of field for FFXIV, in place of the game's blur (Depth of Field: Bokeh).
 *
 * The game has two chains, both between the weather and the bloom composite:
 *   - cutscenes: 0x8B24E473 writes the color with its blur strength in the alpha (0.5 sharp), 0xDAF7FF4C
 *     splits near and far at a quarter of the size, 0xA844A267 and 0xBE150F02 blur them, 0xD6180E59 puts them
 *     over the scene (0x5230A842: far only).
 *   - group pose: 0x0AE6FB29, also with manual focus, writes the color, cut at 10, with a signed strength
 *     (0x69DE11C5: with near and far ranges in meters, in no trace so far),
 *     0xEFA7BAF7 adds the last frames at half size, 0x0A5FD916 splits near and far, 0x09783F01 and 0xED812255
 *     blur them, 0xBBC81D3A puts them over the scene (0x7958ED61: far only).
 * The mod takes the color with the strength, skips the game's blurs and draws the composite itself: before it run
 * a half res prefilter with its mips, the largest radius per tile and the gather of the discs in the shape of the lens
 * (dof_gather).
 * With Full Resolution Edges the cutscenes' first pass (0x8B24E473) is the mod's, with the game's blur too: the game
 * takes the distance from a half res copy (0x56524F7F), whose steps showed around everything sharp.
 * In cutscenes dof_focus tells a lens blur from a weak veil over the whole picture, see dof_share.hlsli.
 */

#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

#include <include/reshade.hpp>

#include <embed/shaders.h>

#include "../../../utils/state.hpp"
#include "../ao/ao_full.hpp"
#include "../core/compute_backup.hpp"
#include "../core/copy_constants.hpp"
#include "../shared.h"
#include "../ui/performance.hpp"

namespace dof {

// Radius of the discs at full strength and Bokeh Size 100, share of the picture's height: as wide as the game's
// blur, from its offsets at 3440x1440. Group pose: 16 taps up to 11 full res pixels twice, then up to 29.
// Cutscenes: the same table once in front, four taps behind (not measured).
struct Radius {
  float in_front;
  float behind;
};
inline constexpr Radius CUTSCENE_RADIUS = {.in_front = 0.0093f, .behind = 0.0048f};
inline constexpr Radius PHOTO_RADIUS = {.in_front = 0.0273f, .behind = 0.0273f};

inline constexpr uint32_t MIPS = 6u;        // read by dof_gather (MAX_LEVEL)
inline constexpr uint32_t TILE_SIZE = 16u;  // dof_common.hlsli DOF_TILE
inline constexpr uint32_t FOCUS_SIZE = 64u;  // dof_share.hlsli DOF_FOCUS_SIZE
inline constexpr uint32_t SAMPLER_SLOT = 15u;
inline constexpr UINT VIEW_DEPTH_FACTOR_BYTES = 16u;

struct State {
  reshade::api::device* device = nullptr;  // the first D3D11 device (as ao_full)
  reshade::api::pipeline prefilter_cutscene = {0u};
  reshade::api::pipeline prefilter_photo = {0u};
  reshade::api::pipeline focus_pass = {0u};
  reshade::api::pipeline downsample = {0u};
  reshade::api::pipeline tiles_pass = {0u};
  reshade::api::pipeline dilate = {0u};
  std::array<reshade::api::pipeline, 3> gather_cutscene = {};  // by setting_shape
  std::array<reshade::api::pipeline, 3> gather_photo = {};
  reshade::api::sampler linear_clamp = {0u};
  bool has_passes = false;
  reshade::api::command_list* chain = nullptr;  // draws a chain: between its first pass and the composite

  // Full Resolution Edges: what 0x56524F7F reads, up to the cutscenes' first pass.
  Microsoft::WRL::ComPtr<ID3D11Buffer> view_depth_factor;
  Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view_depth_factor_view;
  reshade::api::resource_view scene_depth = {0u};

  uint32_t width = 0u;  // the game's color
  uint32_t height = 0u;
  ao_full::Pyramid color;
  ao_full::Pyramid background;  // only what is behind the focus
  ao_full::Texture focus;
  ao_full::Texture tiles;
  ao_full::Texture dilated_tiles;
  ao_full::Texture behind;
  ao_full::Texture front;
};

inline State state;
inline ShaderInjectData* injection = nullptr;
inline float setting_type = 0.f;  // 0 Vanilla, 1 Bokeh
inline float setting_size = 100.f;  // percent
inline float setting_shape = 0.f;  // 0 circle, 1 anamorphic oval, 2 ring
inline float setting_full_resolution = 1.f;

inline bool Enabled(reshade::api::command_list* cmd_list) {
  return setting_type != 0.f && state.has_passes && cmd_list->get_device() == state.device
         && ao_full::state.constants_layout.handle != 0u;
}

inline void DestroyTextures(reshade::api::device* device) {
  ao_full::DestroyPyramid(device, state.color);
  ao_full::DestroyPyramid(device, state.background);
  ao_full::DestroyTexture(device, state.focus);
  ao_full::DestroyTexture(device, state.tiles);
  ao_full::DestroyTexture(device, state.dilated_tiles);
  ao_full::DestroyTexture(device, state.behind);
  ao_full::DestroyTexture(device, state.front);
  state.width = 0u;
  state.height = 0u;
}

inline bool CreateTextures(reshade::api::device* device, uint32_t width, uint32_t height) {
  if (state.width == width && state.height == height) return true;
  DestroyTextures(device);
  const uint32_t half_width = (width + 1u) / 2u;
  const uint32_t half_height = (height + 1u) / 2u;
  const uint32_t tiles_width = (half_width + TILE_SIZE - 1u) / TILE_SIZE;
  const uint32_t tiles_height = (half_height + TILE_SIZE - 1u) / TILE_SIZE;
  constexpr auto COLOR_FORMAT = reshade::api::format::r16g16b16a16_float;
  constexpr auto TILES_FORMAT = reshade::api::format::r16g16_float;
  if (!ao_full::CreatePyramid(device, half_width, half_height, COLOR_FORMAT, state.color)
      || !ao_full::CreatePyramid(device, half_width, half_height, COLOR_FORMAT, state.background)
      || !ao_full::CreateTexture(device, FOCUS_SIZE, 1u, reshade::api::format::r32_float, state.focus)
      || !ao_full::CreateTexture(device, tiles_width, tiles_height, TILES_FORMAT, state.tiles)
      || !ao_full::CreateTexture(device, tiles_width, tiles_height, TILES_FORMAT, state.dilated_tiles)
      || !ao_full::CreateTexture(device, half_width, half_height, COLOR_FORMAT, state.behind)
      || !ao_full::CreateTexture(device, half_width, half_height, COLOR_FORMAT, state.front)) {
    DestroyTextures(device);
    return false;
  }
  state.width = width;
  state.height = height;
  return true;
}

// To t20 .. t22 of the pixel shader.
inline void PushPixelViews(reshade::api::command_list* cmd_list, reshade::api::resource_view first,
                           reshade::api::resource_view second, reshade::api::resource_view third) {
  const reshade::api::resource_view views[3] = {first, second, third};
  cmd_list->push_descriptors(
      reshade::api::shader_stage::pixel, reshade::api::pipeline_layout{0u}, 0,
      reshade::api::descriptor_table_update{{}, 20, 0, 3, reshade::api::descriptor_type::texture_shader_resource_view, views});
}

inline bool OnReplace(reshade::api::command_list* cmd_list) { return Enabled(cmd_list); }

// The first pass of either chain: color and blur strength.
inline bool OnCocDraw(reshade::api::command_list* cmd_list) {
  state.chain = (Enabled(cmd_list) ? cmd_list : nullptr);
  return true;
}

// The half res view depth, right before the cutscenes' first pass: the full res depth it reads and its constants.
inline bool OnHalfDepthDraw(reshade::api::command_list* cmd_list) {
  state.scene_depth = {0u};
  if (setting_full_resolution == 0.f || cmd_list->get_device() != state.device
      || state.view_depth_factor_view == nullptr) return true;
  if (CopyConstants(reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native()), 0u, 0u, VIEW_DEPTH_FACTOR_BYTES,
                    state.view_depth_factor.Get(), 0u)) {
    state.scene_depth = renodx::utils::state::GetBoundResourceView(
        cmd_list, reshade::api::shader_stage::pixel, reshade::api::descriptor_type::shader_resource_view, 0u);
  }
  return true;
}

inline bool OnCutsceneCocDraw(reshade::api::command_list* cmd_list) {
  OnCocDraw(cmd_list);
  if (state.scene_depth.handle == 0u) return true;
  const auto color = renodx::utils::state::GetBoundResourceView(
      cmd_list, reshade::api::shader_stage::pixel, reshade::api::descriptor_type::shader_resource_view, 0u);
  if (cmd_list->get_device() != state.device || color.handle == 0u) {
    state.scene_depth = {0u};
    return true;
  }
  const auto color_desc = state.device->get_resource_desc(state.device->get_resource_from_view(color));
  const auto depth_desc = state.device->get_resource_desc(state.device->get_resource_from_view(state.scene_depth));
  // The shader reads the depth at the pixel drawn.
  if (color_desc.texture.width != depth_desc.texture.width || color_desc.texture.height != depth_desc.texture.height) {
    state.scene_depth = {0u};
    return true;
  }
  PushPixelViews(cmd_list, state.scene_depth,
                 {reinterpret_cast<uint64_t>(state.view_depth_factor_view.Get())}, {0u});
  return true;
}

inline bool OnCutsceneCocReplace(reshade::api::command_list*) { return state.scene_depth.handle != 0u; }

// The game draws into the depth again next frame.
inline void OnCutsceneCocDrawn(reshade::api::command_list* cmd_list) {
  if (state.scene_depth.handle == 0u) return;
  PushPixelViews(cmd_list, {0u}, {0u}, {0u});
  state.scene_depth = {0u};
}

// The game's blurs: only the composite reads their targets. Some are plain filters the game may use elsewhere
// (0xA844A267 ran without the split before it), so they are skipped only behind the first pass.
inline bool OnBlurDraw(reshade::api::command_list* cmd_list) { return cmd_list != state.chain; }

// Before the composite: the discs, from its color input (t0), to t20 / t21. Without them the picture stays sharp.
template <bool IS_PHOTO, bool HAS_FRONT>
bool OnCompositeDraw(reshade::api::command_list* cmd_list) {
  state.chain = nullptr;
  if (!Enabled(cmd_list)) {
    if (cmd_list->get_device() == state.device) DestroyTextures(state.device);
    return true;
  }
  const performance::Scope scope(cmd_list, performance::DEPTH_OF_FIELD);
  PushPixelViews(cmd_list, {0u}, {0u}, {0u});
  const auto source = renodx::utils::state::GetBoundResourceView(
      cmd_list, reshade::api::shader_stage::pixel, reshade::api::descriptor_type::shader_resource_view, 0u);
  if (source.handle == 0u) return true;
  const auto desc = state.device->get_resource_desc(state.device->get_resource_from_view(source));
  if (!CreateTextures(state.device, desc.texture.width, desc.texture.height)) return true;

  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  UINT viewport_count = 1u;
  D3D11_VIEWPORT viewport = {};
  context->RSGetViewports(&viewport_count, &viewport);
  const uint32_t width = std::clamp(static_cast<uint32_t>(std::lround(viewport.Width)), 1u, state.width);
  const uint32_t height = std::clamp(static_cast<uint32_t>(std::lround(viewport.Height)), 1u, state.height);
  const uint32_t half_width = (width + 1u) / 2u;
  const uint32_t half_height = (height + 1u) / 2u;
  const uint32_t tiles_width = (half_width + TILE_SIZE - 1u) / TILE_SIZE;
  const uint32_t tiles_height = (half_height + TILE_SIZE - 1u) / TILE_SIZE;

  constexpr Radius RADIUS = IS_PHOTO ? PHOTO_RADIUS : CUTSCENE_RADIUS;
  const float scale = setting_size * 0.01f * static_cast<float>(half_height);
  injection->custom_pass_0 = (HAS_FRONT ? RADIUS.in_front * scale : 0.f);
  injection->custom_pass_1 = RADIUS.behind * scale;
  injection->custom_pass_2 = static_cast<float>(width);
  injection->custom_pass_3 = static_cast<float>(height);

  {
    const ComputeBackup compute_backup(cmd_list);
    if constexpr (IS_PHOTO) {
      BindPixelConstants(cmd_list, 2u, 1u);  // cWeightSamplingParam
    }
    cmd_list->push_descriptors(
        reshade::api::shader_stage::compute, reshade::api::pipeline_layout{0u}, 0,
        reshade::api::descriptor_table_update{{}, SAMPLER_SLOT, 0, 1, reshade::api::descriptor_type::sampler,
                                              &state.linear_clamp});

    // UAVs first: D3D11 drops an SRV bind of a subresource still bound as UAV.
    ao_full::PushUavs(cmd_list, 0, {state.color.mip_uav[0], state.background.mip_uav[0]});
    ao_full::PushSrvs(cmd_list, 20, {source, {0u}});
    ao_full::Dispatch(cmd_list, (IS_PHOTO ? state.prefilter_photo : state.prefilter_cutscene), half_width, half_height);
    for (uint32_t mip = 1u; mip < MIPS; ++mip) {
      ao_full::PushUavs(cmd_list, 0, {state.color.mip_uav[mip], state.background.mip_uav[mip]});
      ao_full::PushSrvs(cmd_list, 20, {state.color.mip_srv[mip - 1u], state.background.mip_srv[mip - 1u]});
      ao_full::Dispatch(cmd_list, state.downsample, std::max(half_width >> mip, 1u), std::max(half_height >> mip, 1u));
    }

    ao_full::PushUavs(cmd_list, 0, {{0u}, {0u}});
    ao_full::PushSrvs(cmd_list, 20, {state.color.mip_srv[0], {0u}});
    if constexpr (!IS_PHOTO) {
      ao_full::PushUavs(cmd_list, 0, {state.focus.uav});
      ao_full::Dispatch(cmd_list, state.focus_pass, 1u, 1u);
    }
    ao_full::PushUavs(cmd_list, 0, {state.tiles.uav});
    ao_full::Dispatch(cmd_list, state.tiles_pass, tiles_width, tiles_height);
    ao_full::PushUavs(cmd_list, 0, {state.dilated_tiles.uav});
    ao_full::PushSrvs(cmd_list, 20, {state.tiles.srv});
    ao_full::Dispatch(cmd_list, state.dilate, tiles_width, tiles_height);

    ao_full::PushUavs(cmd_list, 0, {state.behind.uav, state.front.uav});
    ao_full::PushSrvs(cmd_list, 20, {state.color.srv, state.dilated_tiles.srv, state.focus.srv, state.background.srv});
    const auto& gather = (IS_PHOTO ? state.gather_photo : state.gather_cutscene);
    ao_full::Dispatch(cmd_list, gather[static_cast<size_t>(setting_shape)], half_width, half_height);
    ao_full::PushSrvs(cmd_list, 20, {{0u}, {0u}, {0u}, {0u}});
  }
  PushPixelViews(cmd_list, state.behind.srv, state.front.srv, state.focus.srv);
  return true;
}

// Behind the composite: the layers are written as compute UAVs next frame.
inline void OnCompositeDrawn(reshade::api::command_list* cmd_list) {
  if (!Enabled(cmd_list)) return;
  PushPixelViews(cmd_list, {0u}, {0u}, {0u});
  injection->custom_pass_0 = 0.f;
  injection->custom_pass_1 = 0.f;
  injection->custom_pass_2 = 0.f;
  injection->custom_pass_3 = 0.f;
}

inline void OnInitDevice(reshade::api::device* device) {
  if (device->get_api() != reshade::api::device_api::d3d11 || state.device != nullptr) return;
  state.device = device;
  state.prefilter_cutscene = ao_full::CreateComputePipeline(device, __dof_prefilter_cutscene);
  state.prefilter_photo = ao_full::CreateComputePipeline(device, __dof_prefilter_photo);
  state.focus_pass = ao_full::CreateComputePipeline(device, __dof_focus);
  state.downsample = ao_full::CreateComputePipeline(device, __dof_downsample);
  state.tiles_pass = ao_full::CreateComputePipeline(device, __dof_tiles);
  state.dilate = ao_full::CreateComputePipeline(device, __dof_dilate);
  state.gather_cutscene = {ao_full::CreateComputePipeline(device, __dof_gather_cutscene),
                           ao_full::CreateComputePipeline(device, __dof_gather_cutscene_oval),
                           ao_full::CreateComputePipeline(device, __dof_gather_cutscene_donut)};
  state.gather_photo = {ao_full::CreateComputePipeline(device, __dof_gather_photo),
                        ao_full::CreateComputePipeline(device, __dof_gather_photo_oval),
                        ao_full::CreateComputePipeline(device, __dof_gather_photo_donut)};
  device->create_sampler(reshade::api::sampler_desc{}, &state.linear_clamp);  // default: linear, clamp
  auto* native = reinterpret_cast<ID3D11Device*>(device->get_native());
  const D3D11_BUFFER_DESC view_depth_factor_desc = {
      .ByteWidth = VIEW_DEPTH_FACTOR_BYTES,
      .Usage = D3D11_USAGE_DEFAULT,
      .BindFlags = D3D11_BIND_SHADER_RESOURCE,
      .MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED,
      .StructureByteStride = VIEW_DEPTH_FACTOR_BYTES,
  };
  native->CreateBuffer(&view_depth_factor_desc, nullptr, &state.view_depth_factor);
  if (state.view_depth_factor != nullptr) {
    native->CreateShaderResourceView(state.view_depth_factor.Get(), nullptr, &state.view_depth_factor_view);
  }
  const auto is_created = [](reshade::api::pipeline pipeline) { return pipeline.handle != 0u; };
  state.has_passes = state.prefilter_cutscene.handle != 0u && state.prefilter_photo.handle != 0u
                     && state.focus_pass.handle != 0u && state.downsample.handle != 0u
                     && state.tiles_pass.handle != 0u && state.dilate.handle != 0u
                     && std::ranges::all_of(state.gather_cutscene, is_created)
                     && std::ranges::all_of(state.gather_photo, is_created)
                     && state.linear_clamp.handle != 0u;
}

inline void OnDestroyDevice(reshade::api::device* device) {
  if (device != state.device) return;
  DestroyTextures(device);
  for (const auto pipeline : {state.prefilter_cutscene, state.prefilter_photo, state.focus_pass, state.downsample,
                              state.tiles_pass, state.dilate, state.gather_cutscene[0], state.gather_cutscene[1],
                              state.gather_cutscene[2], state.gather_photo[0], state.gather_photo[1],
                              state.gather_photo[2]}) {
    if (pipeline.handle != 0u) device->destroy_pipeline(pipeline);
  }
  if (state.linear_clamp.handle != 0u) device->destroy_sampler(state.linear_clamp);
  state = {};
}

inline void OnPresent(reshade::api::command_queue*, reshade::api::swapchain*, const reshade::api::rect*,
                      const reshade::api::rect*, uint32_t, const reshade::api::rect*) {
  state.chain = nullptr;
  state.scene_depth = {0u};
}

inline void Use(DWORD fdw_reason, ShaderInjectData* data) {
  switch (fdw_reason) {
    case DLL_PROCESS_ATTACH:
      injection = data;
      reshade::register_event<reshade::addon_event::init_device>(OnInitDevice);
      reshade::register_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      reshade::register_event<reshade::addon_event::present>(OnPresent);
      break;
    case DLL_PROCESS_DETACH:
      reshade::unregister_event<reshade::addon_event::init_device>(OnInitDevice);
      reshade::unregister_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      reshade::unregister_event<reshade::addon_event::present>(OnPresent);
      break;
  }
}

}  // namespace dof
