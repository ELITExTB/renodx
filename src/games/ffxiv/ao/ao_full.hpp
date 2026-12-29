/*
 * Full resolution AO for FFXIV.
 *
 * The game runs XeGTAO at half resolution: prefilter -> main (0xB88AE7DF) -> 2x denoise ->
 * temporal (0x595895C7, writes u7, b8g8r8a8) -> many lighting/material shaders sample u7 by UV.
 *
 * This keeps the game's chain intact and adds the mod's own full resolution chain:
 *   - the full res depth and G-buffer normal views are looked up where the game binds them
 *     (draw 0x18A005E9, PS t0/t1, after the AO); only the views are kept, the next frame's AO
 *     reads that frame's contents (the G-buffer is written before the AO),
 *   - behind the game's main pass, GT-VBAO or Vanilla (the game's XeGTAO at full res): own full res
 *     depth pyramid (linear depth + material thin compensation, 6 mips) + the full res main pass;
 *     or CORTAO: packed depth/normal (6 mips) + CORTAO main pass (Daniel Isheden, MIT, tests its
 *     rays against the sky horizons of sky_occlusion.hpp too); then 2 spatial denoise passes (own
 *     textures),
 *   - behind the game's temporal pass (its bindings still bound): full res temporal filter into
 *     the mod's own ping-pong result, with the sky occlusion of GT-VBAO and Vanilla (sky_occlusion.hpp)
 *     multiplied in,
 *   - every pixel shader bind of the game's temporal output is redirected to the full res
 *     result (all readers sample it by UV).
 */

#pragma once

#include <d3d11_1.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <initializer_list>
#include <span>
#include <vector>

#include <include/reshade.hpp>

#include "../../../utils/state.hpp"
#include "../core/compute_backup.hpp"
#include "./cortao/occluder_lut.h"
#include "../ui/performance.hpp"
#include "../shared.h"

namespace ao_full {

struct Texture {
  reshade::api::resource resource = {0u};
  reshade::api::resource_view srv = {0u};
  reshade::api::resource_view uav = {0u};
};

inline constexpr uint32_t kPyramidMips = 6u;

// GT-VBAO / Vanilla depth pyramid: r16g16_float, x linear depth, y material thin compensation.
// CORTAO packed data: r32_float (bits: linear depth with a packed normal in the low bits).
struct Pyramid {
  reshade::api::resource resource = {0u};
  reshade::api::resource_view srv = {0u};                     // all mips
  std::array<reshade::api::resource_view, kPyramidMips> mip_srv = {};
  std::array<reshade::api::resource_view, kPyramidMips> mip_uav = {};
};

struct State {
  // The device the pipelines belong to: the first D3D11 device. Tools can create and destroy more
  // D3D11 devices after it (the Dawntrail benchmark with OptiScaler does at startup); each of them
  // used to overwrite the pipelines and reset everything on its destroy, the full res passes then
  // never ran. The game itself creates one device (Dec 2026).
  reshade::api::device* device = nullptr;

  // Pipelines (created once per device).
  reshade::api::pipeline prepass = {0u};
  reshade::api::pipeline downsample = {0u};
  reshade::api::pipeline cortao_prepass = {0u};
  std::array<reshade::api::pipeline, 4> cortao_main = {};  // Low 8, Medium 12, High 16, Ultra 24 samples
  reshade::api::pipeline main = {0u};
  reshade::api::pipeline main_auto = {0u};  // GT-VBAO with auto thickness
  reshade::api::pipeline main_xegtao = {0u};  // Vanilla Full: the game's XeGTAO at full res
  reshade::api::pipeline denoise_a = {0u};
  reshade::api::pipeline denoise_b = {0u};
  reshade::api::pipeline temporal = {0u};
  reshade::api::pipeline_layout constants_layout = {0u};

  // Game views captured at 0x18A005E9 (not owned).
  reshade::api::resource_view depth_srv = {0u};
  reshade::api::resource_view normal_srv = {0u};
  reshade::api::resource depth_resource = {0u};
  reshade::api::resource normal_resource = {0u};

  // Own textures.
  uint32_t width = 0u;
  uint32_t height = 0u;
  Pyramid pyramid;        // GT-VBAO and Vanilla
  Pyramid cortao_packed;  // CORTAO only
  Texture ao_a;
  Texture ao_b;
  Texture edges;
  std::array<Texture, 2> result;
  Texture bent_a;
  Texture bent_b;
  std::array<Texture, 2> bent_result;
  // Copy of g_CameraParameter.m_ViewToViewPrevMatrix (3 float4 rows from CS b0 byte 832) for
  // rotating bent-normal history directions from previous view space into current view space.
  Microsoft::WRL::ComPtr<ID3D11Buffer> bent_view_to_prev;
  Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> bent_view_to_prev_srv;
  uint32_t current = 0u;
  uint32_t last_mode = 0xFFFFFFFFu;  // tracks AO generator switches to invalidate temporal history

  // CORTAO occluder lookup table (device lifetime).
  reshade::api::resource cortao_lut = {0u};
  reshade::api::resource_view cortao_lut_srv = {0u};

  // Per frame.
  // Sky occlusion of this frame (sky_occlusion.hpp, not owned): GT-VBAO's / Vanilla's, multiplied in
  // by the temporal pass, or the horizons and sky data CORTAO's main pass reads.
  reshade::api::resource_view sky_occlusion = {0u};
  reshade::api::resource_view sky_horizons = {0u};
  reshade::api::resource_view sky_data = {0u};
  bool spatial_ready = false;
  bool result_ready = false;
  // result[current ^ 1] holds the previous frame's result: false after (re)creation and after any
  // frame without the temporal pass (AO off, loading), so stale or undefined history isn't blended in.
  bool history_valid = false;
  bool bent_spatial_ready = false;
  bool bent_result_ready = false;
  bool bent_history_valid = false;
  bool bent_camera_ready = false;
  // The game's AO temporal pass ran: the next 0x18A005E9 belongs to the scene with the AO. The
  // character preview (character window) draws 0x18A005E9 too, without the AO chain and earlier
  // in the frame: capturing that one put the preview's depth under the world's AO.
  bool capture_armed = false;

  // The game's temporal outputs (ping-pong, 2 entries), redirected to the full res result.
  // Checked on every pixel shader SRV bind: a tiny vector beats a hash set.
  // Entries not written by the AO for a few frames are dropped, in case the game reuses
  // the texture for something else (pooled resources aren't always destroyed).
  struct GameOutput {
    uint64_t handle;
    uint64_t last_seen;
  };
  std::vector<GameOutput> game_outputs;
  uint64_t frame = 0u;
};

inline State state;
inline ShaderInjectData* injection = nullptr;

inline constexpr float kModeVanilla = 0.f;
inline constexpr float kModeGtvbao = 1.f;
inline constexpr float kModeCortao = 2.f;

inline bool UseCortao() {
  return injection != nullptr && injection->custom_ao_mode == kModeCortao;
}

inline bool UseXegtao() {
  return injection != nullptr && injection->custom_ao_mode == kModeVanilla;
}

// The mod's full res chain: CORTAO (only exists at full resolution), GT-VBAO Full, Vanilla Full
// (the game's XeGTAO at full res). custom_ao_resolution holds the active mode's own setting
// (user_settings.hpp, ApplyDerivedSettings). Vanilla Half and GT-VBAO Half run in the game's chain.
inline bool Enabled() {
  if (injection == nullptr) return false;
  return UseCortao() || injection->custom_ao_resolution != 0.f;
}

inline bool Active() {
  return Enabled() && state.result_ready;
}

// Bent normals are produced by CORTAO and GT-VBAO Full (not Vanilla XeGTAO).
inline bool BentNormalsSupported() {
  return Enabled() && !UseXegtao();
}

inline bool BentNormalsEnabled() {
  if (!BentNormalsSupported()) return false;
  return injection->custom_ao_bent_normals > 0.f
         || injection->custom_ao_specular_occlusion > 0.f
         || injection->custom_ao_debug >= 5.5f;
}

inline bool BentNormalsActive() {
  return BentNormalsEnabled() && state.bent_result_ready;
}

// Debug views 2..5 (Raw AO, Auto Thickness, Occluder Starts, Material IDs): the main pass output,
// not denoised. View 6 (Bent Normals) shows the denoised/temporal bent normal instead.
inline bool RawDebug() {
  return injection != nullptr && injection->custom_ao_debug >= 1.5f && injection->custom_ao_debug < 5.5f;
}

inline reshade::api::resource_view ResultView() {
  if (RawDebug()) return state.ao_a.srv;
  return state.result[state.current].srv;
}

inline reshade::api::resource_view BentNormalView() {
  return state.bent_result[state.current].srv;
}

// Native SRV of this frame's bent normal for Composite_0x3ED01E99 (null when off, not ready, or
// when the composite draws a different resolution such as the character preview).
inline ID3D11ShaderResourceView* CompositeBentNormalView(reshade::api::command_list* cmd_list) {
  if (!BentNormalsActive() || cmd_list->get_device() != state.device) return nullptr;
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
  context->PSGetShaderResources(10u, 1u, &view);
  Microsoft::WRL::ComPtr<ID3D11Resource> resource;
  if (view != nullptr) {
    view->GetResource(&resource);
  }
  Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
  if (resource == nullptr || FAILED(resource.As(&texture))) return nullptr;
  D3D11_TEXTURE2D_DESC desc;
  texture->GetDesc(&desc);
  if (desc.Width != state.width || desc.Height != state.height) return nullptr;
  return reinterpret_cast<ID3D11ShaderResourceView*>(state.bent_result[state.current].srv.handle);
}

// Bent normal SRV for character/object material draws (renodx\ffxiv-materials.pak, PS t24):
// checks that render target 0 matches the full-res AO dimensions so smaller targets (e.g. the
// character preview window) never sample the world's bent normals.
inline reshade::api::resource_view MaterialBentNormalView(reshade::api::command_list* cmd_list) {
  if (!BentNormalsActive() || cmd_list->get_device() != state.device) return {0u};
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv;
  context->OMGetRenderTargets(1u, &rtv, nullptr);
  Microsoft::WRL::ComPtr<ID3D11Resource> resource;
  if (rtv != nullptr) {
    rtv->GetResource(&resource);
  }
  Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
  if (resource == nullptr || FAILED(resource.As(&texture))) return {0u};
  D3D11_TEXTURE2D_DESC desc = {};
  texture->GetDesc(&desc);
  if (desc.Width != state.width || desc.Height != state.height) return {0u};
  return state.bent_result[state.current].srv;
}

// ----------------------------------------------------------------------------------------------
// Resources

inline void DestroyTexture(reshade::api::device* device, Texture& texture) {
  if (texture.uav.handle != 0u) device->destroy_resource_view(texture.uav);
  if (texture.srv.handle != 0u) device->destroy_resource_view(texture.srv);
  if (texture.resource.handle != 0u) device->destroy_resource(texture.resource);
  texture = {};
}

inline bool CreateTexture(reshade::api::device* device, uint32_t width, uint32_t height,
                          reshade::api::format format, Texture& texture) {
  reshade::api::resource_desc desc = {};
  desc.type = reshade::api::resource_type::texture_2d;
  desc.texture = {width, height, 1, 1, format, 1};
  desc.heap = reshade::api::memory_heap::gpu_only;
  desc.usage = reshade::api::resource_usage::shader_resource | reshade::api::resource_usage::unordered_access;
  desc.flags = reshade::api::resource_flags::none;
  if (!device->create_resource(desc, nullptr, reshade::api::resource_usage::shader_resource, &texture.resource)) {
    texture = {};
    return false;
  }
  device->create_resource_view(texture.resource, reshade::api::resource_usage::shader_resource,
                               reshade::api::resource_view_desc(format), &texture.srv);
  device->create_resource_view(texture.resource, reshade::api::resource_usage::unordered_access,
                               reshade::api::resource_view_desc(format), &texture.uav);
  return texture.srv.handle != 0u && texture.uav.handle != 0u;
}

inline void DestroyPyramid(reshade::api::device* device, Pyramid& pyramid) {
  for (auto view : pyramid.mip_srv) {
    if (view.handle != 0u) device->destroy_resource_view(view);
  }
  for (auto view : pyramid.mip_uav) {
    if (view.handle != 0u) device->destroy_resource_view(view);
  }
  if (pyramid.srv.handle != 0u) device->destroy_resource_view(pyramid.srv);
  if (pyramid.resource.handle != 0u) device->destroy_resource(pyramid.resource);
  pyramid = {};
}

inline bool CreatePyramid(reshade::api::device* device, uint32_t width, uint32_t height,
                          reshade::api::format format, Pyramid& pyramid) {
  reshade::api::resource_desc desc = {};
  desc.type = reshade::api::resource_type::texture_2d;
  desc.texture = {width, height, 1, static_cast<uint16_t>(kPyramidMips), format, 1};
  desc.heap = reshade::api::memory_heap::gpu_only;
  desc.usage = reshade::api::resource_usage::shader_resource | reshade::api::resource_usage::unordered_access;
  desc.flags = reshade::api::resource_flags::none;
  if (!device->create_resource(desc, nullptr, reshade::api::resource_usage::shader_resource, &pyramid.resource)) {
    pyramid = {};
    return false;
  }
  bool ok = device->create_resource_view(
      pyramid.resource, reshade::api::resource_usage::shader_resource,
      reshade::api::resource_view_desc(reshade::api::resource_view_type::texture_2d, format, 0, kPyramidMips, 0, 1),
      &pyramid.srv);
  for (uint32_t mip = 0; ok && mip < kPyramidMips; ++mip) {
    ok = device->create_resource_view(
             pyramid.resource, reshade::api::resource_usage::shader_resource,
             reshade::api::resource_view_desc(reshade::api::resource_view_type::texture_2d, format, mip, 1, 0, 1),
             &pyramid.mip_srv[mip])
         && device->create_resource_view(
             pyramid.resource, reshade::api::resource_usage::unordered_access,
             reshade::api::resource_view_desc(reshade::api::resource_view_type::texture_2d, format, mip, 1, 0, 1),
             &pyramid.mip_uav[mip]);
  }
  if (!ok) DestroyPyramid(device, pyramid);
  return ok;
}

inline void DestroyBentTextures(reshade::api::device* device) {
  DestroyTexture(device, state.bent_a);
  DestroyTexture(device, state.bent_b);
  for (auto& result : state.bent_result) {
    DestroyTexture(device, result);
  }
  state.bent_view_to_prev_srv.Reset();
  state.bent_view_to_prev.Reset();
  state.bent_spatial_ready = false;
  state.bent_result_ready = false;
  state.bent_history_valid = false;
  state.bent_camera_ready = false;
}

inline void DestroyTextures(reshade::api::device* device) {
  DestroyPyramid(device, state.pyramid);
  DestroyPyramid(device, state.cortao_packed);
  DestroyTexture(device, state.ao_a);
  DestroyTexture(device, state.ao_b);
  DestroyTexture(device, state.edges);
  for (auto& result : state.result) DestroyTexture(device, result);
  DestroyBentTextures(device);
  state.width = 0u;
  state.height = 0u;
  state.last_mode = 0xFFFFFFFFu;
  state.spatial_ready = false;
  state.result_ready = false;
  state.history_valid = false;
}

inline bool EnsureTextures(reshade::api::device* device, uint32_t width, uint32_t height) {
  if (width != state.width || height != state.height || state.ao_a.resource.handle == 0u) {
    DestroyTextures(device);
    bool ok = CreateTexture(device, width, height, reshade::api::format::r16g16_unorm, state.ao_a)
              && CreateTexture(device, width, height, reshade::api::format::r16g16_unorm, state.ao_b)
              && CreateTexture(device, width, height, reshade::api::format::r8_unorm, state.edges)
              && CreateTexture(device, width, height, reshade::api::format::r8g8b8a8_unorm, state.result[0])
              && CreateTexture(device, width, height, reshade::api::format::r8g8b8a8_unorm, state.result[1]);
    if (!ok) {
      DestroyTextures(device);
      return false;
    }
    state.width = width;
    state.height = height;
  }

  if (BentNormalsEnabled()) {
    if (state.bent_a.resource.handle == 0u) {
      const bool ok = CreateTexture(device, width, height, reshade::api::format::r8g8b8a8_unorm, state.bent_a)
                      && CreateTexture(device, width, height, reshade::api::format::r8g8b8a8_unorm, state.bent_b)
                      && CreateTexture(device, width, height, reshade::api::format::r8g8b8a8_unorm, state.bent_result[0])
                      && CreateTexture(device, width, height, reshade::api::format::r8g8b8a8_unorm, state.bent_result[1]);
      if (!ok) {
        DestroyBentTextures(device);
      }
    }
  } else if (state.bent_a.resource.handle != 0u) {
    DestroyBentTextures(device);
  }

  // Only the active mode's pyramid exists (switching modes in the menu recreates it once).
  const bool cortao = UseCortao();
  Pyramid& needed = (cortao ? state.cortao_packed : state.pyramid);
  DestroyPyramid(device, (cortao ? state.pyramid : state.cortao_packed));
  if (needed.resource.handle != 0u) return true;
  return CreatePyramid(device, width, height,
                       (cortao ? reshade::api::format::r32_float : reshade::api::format::r16g16_float), needed);
}

// ----------------------------------------------------------------------------------------------
// Pipelines

inline reshade::api::pipeline CreateComputePipeline(reshade::api::device* device, std::span<const uint8_t> code) {
  reshade::api::shader_desc desc = {};
  desc.code = code.data();
  desc.code_size = code.size();
  reshade::api::pipeline_subobject subobject = {reshade::api::pipeline_subobject_type::compute_shader, 1, &desc};
  reshade::api::pipeline pipeline = {0u};
  device->create_pipeline(reshade::api::pipeline_layout{0u}, 1, &subobject, &pipeline);
  return pipeline;
}

inline void CreateCortaoLut(reshade::api::device* device) {
  const auto format = reshade::api::format::r16_unorm;
  reshade::api::resource_desc desc = {};
  desc.type = reshade::api::resource_type::texture_3d;
  desc.texture = {cortao::kOccluderLutWidth, cortao::kOccluderLutHeight,
                  static_cast<uint16_t>(cortao::kOccluderLutDepth), 1, format, 1};
  desc.heap = reshade::api::memory_heap::gpu_only;
  desc.usage = reshade::api::resource_usage::shader_resource;
  desc.flags = reshade::api::resource_flags::none;
  reshade::api::subresource_data data = {};
  data.data = const_cast<uint16_t*>(cortao::kOccluderLut);
  data.row_pitch = cortao::kOccluderLutWidth * sizeof(uint16_t);
  data.slice_pitch = cortao::kOccluderLutWidth * cortao::kOccluderLutHeight * sizeof(uint16_t);
  if (!device->create_resource(desc, &data, reshade::api::resource_usage::shader_resource, &state.cortao_lut)) {
    state.cortao_lut = {0u};
    return;
  }
  if (!device->create_resource_view(
          state.cortao_lut, reshade::api::resource_usage::shader_resource,
          reshade::api::resource_view_desc(reshade::api::resource_view_type::texture_3d, format, 0, 1, 0, 1),
          &state.cortao_lut_srv)) {
    device->destroy_resource(state.cortao_lut);
    state.cortao_lut = {0u};
    state.cortao_lut_srv = {0u};
  }
}

inline void OnInitDevice(reshade::api::device* device) {
  if (device->get_api() != reshade::api::device_api::d3d11 || state.device != nullptr) return;
  state.device = device;
  state.cortao_prepass = CreateComputePipeline(device, __ao_cortao_prepass);
  state.cortao_main[0] = CreateComputePipeline(device, __ao_cortao_main_low);
  state.cortao_main[1] = CreateComputePipeline(device, __ao_cortao_main_medium);
  state.cortao_main[2] = CreateComputePipeline(device, __ao_cortao_main_high);
  state.cortao_main[3] = CreateComputePipeline(device, __ao_cortao_main_ultra);
  CreateCortaoLut(device);
  state.prepass = CreateComputePipeline(device, __ao_full_prepass);
  state.downsample = CreateComputePipeline(device, __ao_full_downsample);
  state.main = CreateComputePipeline(device, __ao_full_main);
  state.main_auto = CreateComputePipeline(device, __ao_full_main_auto);
  state.main_xegtao = CreateComputePipeline(device, __ao_full_main_xegtao);
  state.denoise_a = CreateComputePipeline(device, __ao_full_denoise_a);
  state.denoise_b = CreateComputePipeline(device, __ao_full_denoise_b);
  state.temporal = CreateComputePipeline(device, __ao_full_temporal);

  reshade::api::pipeline_layout_param param;
  param.type = reshade::api::pipeline_layout_param_type::push_constants;
  param.push_constants.count = sizeof(ShaderInjectData) / 4;
  param.push_constants.dx_register_index = 13;
  param.push_constants.visibility = reshade::api::shader_stage::compute;
  device->create_pipeline_layout(1, &param, &state.constants_layout);
}

inline void OnDestroyDevice(reshade::api::device* device) {
  if (device != state.device) return;
  DestroyTextures(device);
  if (state.cortao_lut_srv.handle != 0u) device->destroy_resource_view(state.cortao_lut_srv);
  if (state.cortao_lut.handle != 0u) device->destroy_resource(state.cortao_lut);
  for (auto* pipeline : {&state.cortao_prepass, &state.cortao_main[0], &state.cortao_main[1],
                         &state.cortao_main[2], &state.cortao_main[3],
                         &state.prepass, &state.downsample, &state.main, &state.main_auto, &state.main_xegtao, &state.denoise_a, &state.denoise_b, &state.temporal}) {
    if (pipeline->handle != 0u) device->destroy_pipeline(*pipeline);
    *pipeline = {0u};
  }
  if (state.constants_layout.handle != 0u) device->destroy_pipeline_layout(state.constants_layout);
  state = {};
}

inline uint32_t QualityIndex() {
  return std::min(static_cast<uint32_t>(std::max(injection->custom_ao_quality, 0.f)), 3u);
}

inline reshade::api::pipeline MainPipeline() {
  if (UseXegtao()) return state.main_xegtao;
  return injection != nullptr && injection->custom_ao_thickness_mode != 1.f ? state.main_auto : state.main;
}

inline bool PipelinesReady() {
  if (UseCortao()) {
    if (state.cortao_prepass.handle == 0u || state.cortao_main[QualityIndex()].handle == 0u
        || state.cortao_lut_srv.handle == 0u) {
      return false;
    }
  } else if (state.prepass.handle == 0u || state.downsample.handle == 0u || MainPipeline().handle == 0u) {
    return false;
  }
  return state.denoise_a.handle != 0u && state.denoise_b.handle != 0u
         && state.temporal.handle != 0u && state.constants_layout.handle != 0u;
}

// ----------------------------------------------------------------------------------------------
// Binding helpers (D3D11: layout 0, binding = slot)

inline void PushViews(reshade::api::command_list* cmd_list, reshade::api::descriptor_type type,
                      uint32_t slot, std::initializer_list<reshade::api::resource_view> views) {
  // Up to 16 views per call (D3D11 has 128 SRV and 8 UAV slots per stage; the SSR passes bind 9).
  std::array<reshade::api::resource_view, 16> list = {};
  uint32_t count = 0;
  for (auto view : views) {
    if (count == list.size()) break;
    list[count++] = view;
  }
  cmd_list->push_descriptors(
      reshade::api::shader_stage::compute, reshade::api::pipeline_layout{0u}, 0,
      reshade::api::descriptor_table_update{{}, slot, 0, count, type, list.data()});
}

inline void PushSrvs(reshade::api::command_list* cmd_list, uint32_t slot, std::initializer_list<reshade::api::resource_view> views) {
  PushViews(cmd_list, reshade::api::descriptor_type::shader_resource_view, slot, views);
}

inline void PushUavs(reshade::api::command_list* cmd_list, uint32_t slot, std::initializer_list<reshade::api::resource_view> views) {
  PushViews(cmd_list, reshade::api::descriptor_type::unordered_access_view, slot, views);
}

inline void Dispatch(reshade::api::command_list* cmd_list, reshade::api::pipeline pipeline,
                     uint32_t width = 0u, uint32_t height = 0u, uint32_t group_size = 8u) {
  if (width == 0u) width = state.width;
  if (height == 0u) height = state.height;
  cmd_list->bind_pipeline(reshade::api::pipeline_stage::compute_shader, pipeline);
  cmd_list->push_constants(reshade::api::shader_stage::compute, state.constants_layout, 0, 0,
                           sizeof(ShaderInjectData) / 4, injection);
  cmd_list->dispatch((width + group_size - 1u) / group_size, (height + group_size - 1u) / group_size, 1u);
}

// ----------------------------------------------------------------------------------------------
// Hooks

// Behind the game's AO main pass: its constants, prefiltered depth (t0, s0) and Hilbert LUT (t1)
// are still bound. Runs the full res main pass and the two spatial denoise passes.
inline void OnMainPassDrawn(reshade::api::command_list* cmd_list) {
  state.spatial_ready = false;
  state.bent_spatial_ready = false;
  state.bent_camera_ready = false;
  if (!Enabled() || !PipelinesReady()) return;
  if (state.depth_srv.handle == 0u || state.normal_srv.handle == 0u) return;

  auto* device = cmd_list->get_device();
  if (state.normal_resource.handle == 0u) return;
  auto normal_desc = device->get_resource_desc(state.normal_resource);
  if (!EnsureTextures(device, normal_desc.texture.width, normal_desc.texture.height)) return;
  const uint32_t current_mode = (UseCortao() ? 2u : (UseXegtao() ? 0u : 1u));
  if (state.last_mode != current_mode) {
    state.history_valid = false;
    state.bent_history_valid = false;
    state.last_mode = current_mode;
  }
  const bool run_bent = BentNormalsEnabled() && state.bent_a.uav.handle != 0u && !RawDebug();
  if (run_bent) {
    // Copy m_ViewToViewPrevMatrix (3 float4 rows at byte 832 of g_CameraParameter, bound at CS b0)
    // so the temporal pass can rotate previous-frame bent normals into current view space.
    auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
    Microsoft::WRL::ComPtr<ID3D11Buffer> camera;
    UINT first_constant = 0u;
    UINT num_constants = 0u;
    if (Microsoft::WRL::ComPtr<ID3D11DeviceContext1> context1; SUCCEEDED(context->QueryInterface(IID_PPV_ARGS(&context1)))) {
      context1->CSGetConstantBuffers1(0u, 1u, &camera, &first_constant, &num_constants);
    } else {
      context->CSGetConstantBuffers(0u, 1u, &camera);
    }
    if (camera != nullptr) {
      D3D11_BUFFER_DESC camera_desc = {};
      camera->GetDesc(&camera_desc);
      const UINT bound_end = (num_constants != 0u ? std::min((first_constant + num_constants) * 16u, camera_desc.ByteWidth)
                                                  : camera_desc.ByteWidth);
      constexpr UINT kViewToViewPrevOffset = 52u * 16u;
      constexpr UINT kViewToViewPrevBytes = 3u * 16u;
      const UINT src_begin = first_constant * 16u + kViewToViewPrevOffset;
      const UINT src_end = src_begin + kViewToViewPrevBytes;
      if (src_end <= bound_end) {
        if (state.bent_view_to_prev_srv == nullptr) {
          Microsoft::WRL::ComPtr<ID3D11Device> d3d_device;
          context->GetDevice(&d3d_device);
          const D3D11_BUFFER_DESC desc = {
              .ByteWidth = kViewToViewPrevBytes,
              .Usage = D3D11_USAGE_DEFAULT,
              .BindFlags = D3D11_BIND_SHADER_RESOURCE,
              .CPUAccessFlags = 0u,
              .MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED,
              .StructureByteStride = 16u,
          };
          D3D11_SHADER_RESOURCE_VIEW_DESC srv_desc = {
              .Format = DXGI_FORMAT_UNKNOWN,
              .ViewDimension = D3D11_SRV_DIMENSION_BUFFER,
          };
          srv_desc.Buffer.FirstElement = 0u;
          srv_desc.Buffer.NumElements = 3u;
          if (FAILED(d3d_device->CreateBuffer(&desc, nullptr, &state.bent_view_to_prev))
              || FAILED(d3d_device->CreateShaderResourceView(state.bent_view_to_prev.Get(), &srv_desc,
                                                             &state.bent_view_to_prev_srv))) {
            state.bent_view_to_prev_srv.Reset();
            state.bent_view_to_prev.Reset();
          }
        }
        if (state.bent_view_to_prev_srv != nullptr) {
          const D3D11_BOX box = {.left = src_begin, .top = 0u, .front = 0u, .right = src_end, .bottom = 1u, .back = 1u};
          context->CopySubresourceRegion(state.bent_view_to_prev.Get(), 0u, 0u, 0u, 0u, camera.Get(), 0u, &box);
          state.bent_camera_ready = true;
        }
      }
    }
  }
  const ComputeBackup compute_backup(cmd_list);  // the game's bindings back at the end
  // Timed in two rows: CORTAO's main pass on its own (performance.hpp), the rest as the AO.
  std::optional<performance::Scope> scope(std::in_place, cmd_list, performance::AMBIENT_OCCLUSION);

  if (UseCortao()) {
    // CORTAO: packed depth + normal with all mips in one pass, then the main pass (AO + edges + optional bent normal).
    PushSrvs(cmd_list, 20, {state.depth_srv, state.normal_srv});
    PushUavs(cmd_list, 0, {state.cortao_packed.mip_uav[0], state.cortao_packed.mip_uav[1],
                           state.cortao_packed.mip_uav[2], state.cortao_packed.mip_uav[3],
                           state.cortao_packed.mip_uav[4], state.cortao_packed.mip_uav[5]});
    Dispatch(cmd_list, state.cortao_prepass);
    PushUavs(cmd_list, 0, {{0u}, {0u}, {0u}, {0u}, {0u}, {0u}});

    scope.reset();
    scope.emplace(cmd_list, performance::AO_CORTAO_MAIN);
    PushSrvs(cmd_list, 26, {state.cortao_packed.srv, state.cortao_lut_srv, state.sky_horizons, state.sky_data});
    PushUavs(cmd_list, 0, {state.ao_a.uav, state.edges.uav,
                           (run_bent ? state.bent_a.uav : reshade::api::resource_view{0u})});
    Dispatch(cmd_list, state.cortao_main[QualityIndex()], 0u, 0u, 16u);
    PushUavs(cmd_list, 0, {{0u}, {0u}, {0u}});
    PushSrvs(cmd_list, 26, {{0u}, {0u}, {0u}, {0u}});
    scope.reset();
    scope.emplace(cmd_list, performance::AMBIENT_OCCLUSION);
  } else {
    // GT-VBAO / Vanilla: depth pyramid, mip 0 from the game's full res depth + materials, then the mips.
    PushSrvs(cmd_list, 20, {state.depth_srv, state.normal_srv});
    PushUavs(cmd_list, 0, {state.pyramid.mip_uav[0]});
    Dispatch(cmd_list, state.prepass);
    for (uint32_t mip = 1; mip < kPyramidMips; ++mip) {
      // UAV first: D3D11 drops an SRV bind of a subresource still bound as UAV.
      PushUavs(cmd_list, 0, {state.pyramid.mip_uav[mip]});
      PushSrvs(cmd_list, 25, {state.pyramid.mip_srv[mip - 1]});
      Dispatch(cmd_list, state.downsample, std::max(state.width >> mip, 1u), std::max(state.height >> mip, 1u));
    }
    PushUavs(cmd_list, 0, {{0u}});
    PushSrvs(cmd_list, 25, {{0u}});

    PushSrvs(cmd_list, 20, {state.pyramid.srv, state.normal_srv});
    PushUavs(cmd_list, 0, {state.ao_a.uav, state.edges.uav,
                           (run_bent ? state.bent_a.uav : reshade::api::resource_view{0u})});
    Dispatch(cmd_list, MainPipeline());
    PushUavs(cmd_list, 0, {{0u}, {0u}, {0u}});
  }

  if (!RawDebug()) {  // raw debug views: ao_a keeps the main pass output
    PushSrvs(cmd_list, 22, {state.ao_a.srv, state.edges.srv,
                            (run_bent ? state.bent_a.srv : reshade::api::resource_view{0u})});
    PushUavs(cmd_list, 0, {state.ao_b.uav,
                           (run_bent ? state.bent_b.uav : reshade::api::resource_view{0u})});
    Dispatch(cmd_list, state.denoise_a);
    PushUavs(cmd_list, 0, {{0u}, {0u}});

    PushSrvs(cmd_list, 22, {state.ao_b.srv, state.edges.srv,
                            (run_bent ? state.bent_b.srv : reshade::api::resource_view{0u})});
    PushUavs(cmd_list, 0, {state.ao_a.uav,
                           (run_bent ? state.bent_a.uav : reshade::api::resource_view{0u})});
    Dispatch(cmd_list, state.denoise_b);
    PushUavs(cmd_list, 0, {{0u}, {0u}});
    PushSrvs(cmd_list, 24, {{0u}});
  }

  PushSrvs(cmd_list, 20, {{0u}, {0u}, {0u}, {0u}});
  scope.reset();
  state.spatial_ready = true;
  state.bent_spatial_ready = run_bent;
}

// Behind the game's AO temporal pass (0x595895C7): its velocity (t0), depths (t3/t4), samplers
// and constants are still bound. Remembers the game's output (u7, ping-pong) for the redirect
// and runs the full res temporal pass.
inline void OnTemporalPassDrawn(reshade::api::command_list* cmd_list) {
  state.capture_armed = true;
  if (!state.spatial_ready) return;
  const bool run_bent = state.bent_spatial_ready && state.bent_result[state.current].uav.handle != 0u;
  state.spatial_ready = false;
  state.bent_spatial_ready = false;
  if (!Enabled() || !PipelinesReady()) return;

  auto game_output = renodx::utils::state::GetBoundResourceView(
      cmd_list, reshade::api::shader_stage::compute, reshade::api::descriptor_type::unordered_access_view, 7u);
  if (game_output.handle == 0u) return;
  auto game_resource = cmd_list->get_device()->get_resource_from_view(game_output);
  if (game_resource.handle == 0u) return;
  auto known = std::ranges::find(state.game_outputs, game_resource.handle, &State::GameOutput::handle);
  if (known != state.game_outputs.end()) {
    known->last_seen = state.frame;
  } else {
    state.game_outputs.push_back({game_resource.handle, state.frame});
  }

  const ComputeBackup compute_backup(cmd_list);  // the game's bindings back at the end
  const uint32_t history = state.current ^ 1u;
  const bool use_bent_history = run_bent && state.bent_history_valid && state.bent_camera_ready
                                && state.bent_view_to_prev_srv != nullptr;
  const reshade::api::resource_view bent_camera_view =
      (use_bent_history ? reshade::api::resource_view{reinterpret_cast<uint64_t>(state.bent_view_to_prev_srv.Get())}
                        : reshade::api::resource_view{0u});
  PushSrvs(cmd_list, 22, {state.ao_a.srv, state.sky_occlusion,
                          (state.history_valid ? state.result[history].srv : reshade::api::resource_view{0u}),
                          (run_bent ? state.bent_a.srv : reshade::api::resource_view{0u}),
                          (use_bent_history ? state.bent_result[history].srv : reshade::api::resource_view{0u}),
                          bent_camera_view});
  PushUavs(cmd_list, 0, {state.result[state.current].uav,
                         (run_bent ? state.bent_result[state.current].uav : reshade::api::resource_view{0u})});
  Dispatch(cmd_list, state.temporal);
  PushUavs(cmd_list, 0, {{0u}, {0u}});
  PushSrvs(cmd_list, 22, {{0u}, {0u}, {0u}, {0u}, {0u}, {0u}});

  state.result_ready = true;
  state.bent_result_ready = run_bent;
  state.bent_camera_ready = false;
}

// Draw 0x18A005E9 (full res view depth/normal z, right after the AO chain) binds the full res
// hardware depth (t0) and G-buffer normals (t1): remembers the views for the full res AO (no copy).
// Only the one right after the AO temporal pass (see capture_armed).
inline bool OnViewDepthDraw(reshade::api::command_list* cmd_list) {
  if (!state.capture_armed) return true;
  state.capture_armed = false;
  auto depth = renodx::utils::state::GetBoundResourceView(
      cmd_list, reshade::api::shader_stage::pixel, reshade::api::descriptor_type::shader_resource_view, 0u);
  auto normal = renodx::utils::state::GetBoundResourceView(
      cmd_list, reshade::api::shader_stage::pixel, reshade::api::descriptor_type::shader_resource_view, 1u);
  if (depth.handle == 0u || normal.handle == 0u) return true;
  if (depth.handle != state.depth_srv.handle || normal.handle != state.normal_srv.handle) {
    auto* device = cmd_list->get_device();
    state.depth_srv = depth;
    state.normal_srv = normal;
    state.depth_resource = device->get_resource_from_view(depth);
    state.normal_resource = device->get_resource_from_view(normal);
  }
  return true;
}

// Redirects pixel shader binds of the game's temporal output to the full res result.
inline void OnPushDescriptors(reshade::api::command_list* cmd_list, reshade::api::shader_stage stages,
                              reshade::api::pipeline_layout layout, uint32_t layout_param,
                              const reshade::api::descriptor_table_update& update) {
  if (!Active() || update.count == 0u) return;
  if ((static_cast<uint32_t>(stages) & static_cast<uint32_t>(reshade::api::shader_stage::pixel)) == 0u) return;
  if (update.type != reshade::api::descriptor_type::shader_resource_view) return;

  auto* device = cmd_list->get_device();
  const auto* views = static_cast<const reshade::api::resource_view*>(update.descriptors);
  for (uint32_t i = 0; i < update.count; ++i) {
    if (views[i].handle == 0u) continue;
    auto resource = device->get_resource_from_view(views[i]);
    if (std::ranges::find(state.game_outputs, resource.handle, &State::GameOutput::handle) == state.game_outputs.end()) continue;

    auto view = ResultView();
    cmd_list->push_descriptors(
        stages, layout, layout_param,
        reshade::api::descriptor_table_update{update.table, update.binding + i, update.array_offset, 1,
                                              update.type, &view});
  }
}

inline void OnPresent(reshade::api::command_queue*, reshade::api::swapchain*, const reshade::api::rect*,
                      const reshade::api::rect*, uint32_t, const reshade::api::rect*) {
  if (state.result_ready) state.current ^= 1u;
  state.history_valid = state.result_ready;
  state.result_ready = false;
  state.spatial_ready = false;
  state.bent_history_valid = state.bent_result_ready;
  state.bent_result_ready = false;
  state.bent_spatial_ready = false;
  state.capture_armed = false;
  state.sky_occlusion = {0u};
  state.sky_horizons = {0u};
  state.sky_data = {0u};
  ++state.frame;
  std::erase_if(state.game_outputs, [](const State::GameOutput& output) { return state.frame - output.last_seen > 4u; });
  if (!BentNormalsEnabled() && state.device != nullptr && state.bent_a.resource.handle != 0u) {
    DestroyBentTextures(state.device);
  }
}

inline void ForgetCaptures() {
  state.depth_srv = {0u};
  state.normal_srv = {0u};
  state.depth_resource = {0u};
  state.normal_resource = {0u};
}

inline void OnDestroyResource(reshade::api::device*, reshade::api::resource resource) {
  if (resource.handle == 0u) return;
  std::erase_if(state.game_outputs, [&](const State::GameOutput& output) { return output.handle == resource.handle; });
  if (resource.handle == state.depth_resource.handle || resource.handle == state.normal_resource.handle) ForgetCaptures();
}

inline void OnDestroyResourceView(reshade::api::device*, reshade::api::resource_view view) {
  if (view.handle == 0u) return;
  if (view.handle == state.depth_srv.handle || view.handle == state.normal_srv.handle) ForgetCaptures();
}

inline void Use(DWORD fdw_reason, ShaderInjectData* data) {
  switch (fdw_reason) {
    case DLL_PROCESS_ATTACH:
      injection = data;
      reshade::register_event<reshade::addon_event::init_device>(OnInitDevice);
      reshade::register_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      reshade::register_event<reshade::addon_event::push_descriptors>(OnPushDescriptors);
      reshade::register_event<reshade::addon_event::present>(OnPresent);
      reshade::register_event<reshade::addon_event::destroy_resource>(OnDestroyResource);
      reshade::register_event<reshade::addon_event::destroy_resource_view>(OnDestroyResourceView);
      break;
    case DLL_PROCESS_DETACH:
      reshade::unregister_event<reshade::addon_event::init_device>(OnInitDevice);
      reshade::unregister_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      reshade::unregister_event<reshade::addon_event::push_descriptors>(OnPushDescriptors);
      reshade::unregister_event<reshade::addon_event::present>(OnPresent);
      reshade::unregister_event<reshade::addon_event::destroy_resource>(OnDestroyResource);
      reshade::unregister_event<reshade::addon_event::destroy_resource_view>(OnDestroyResourceView);
      break;
  }
}

}  // namespace ao_full
