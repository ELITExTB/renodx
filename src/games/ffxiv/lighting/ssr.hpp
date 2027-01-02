/*
 * Screen space reflections for FFXIV's world (stage 2b: half res rays sampled from the roughness'
 * GGX lobe, resolved at full res; ideas from AMD FidelityFX SSSR, own implementation).
 *
 * The background composite (0x3ED01E99) reflects the ambient probes' cubemaps. The mod's copy of
 * it (Composite_0x3ED01E99, composite.hpp) replaces that reflection where a screen space ray hits
 * (ssr_sample.hlsli). Right before the first background composite of the frame, with its bound
 * view positions (t10), G-buffers 0/1/4 (t5/t6/t9) and camera constants (b0/b1, rebound to the
 * compute stage):
 *   - ssr_hiz_build / ssr_hiz_downsample: Hi-Z pyramid of the view positions (closest and
 *     farthest 1 / depth per cell, levels 1 to 6),
 *   - ssr_trace: half res, each texel one of its 2x2 pixels (rotating per frame), one ray (mirror
 *     on near mirrors, else GGX VNDF) through the Hi-Z cells down to the view positions; a hit takes
 *     the previous frame's scene color (scene_color.hpp) at the hit surface, if last frame's view
 *     positions (previous_positions.hpp) show the same surface there.
 *     Writes color, ray (direction, hit distance, pdf) and surface (normal, roughness),
 *   - ssr_resolve: full res, each pixel from the rays of its 3x3 half res neighborhood (pdf ratio,
 *     bilateral by plane, normal and roughness, compressed average against single bright hits),
 *   - ssr_temporal: full res, averaged over frames (last frame's result found at the surface and at
 *     the reflection's virtual image, clamped to the current neighborhood), two history pairs
 *     swapped each frame,
 *   - ssr_blur_a / ssr_blur_b: full res, two 3x3 bilateral passes in compressed colors, the second
 *     spaced by roughness (the history stays unblurred; pass A writes into resolved, free by then),
 * and the composite reads the result at t21, bound by composite.hpp.
 * Tiles: ssr_hiz_build marks each 8x8 tile that can hold a reflection (a surface smoother than the
 * max roughness, or any tile in a debug view) in a small r8_uint texture (cleared first, one per
 * history pair). Trace, resolve, temporal and both blur passes leave the other tiles untouched (no
 * work and no copy of zeros through the full res targets; taps into them are skipped), the
 * composite reads the mark (t22) and takes no reflection there, and the temporal pass reads last
 * frame's marks: a history texel of an unmarked tile counts as no reflection (0, count 0), what it
 * held before.
 * The game's own screen space reflections ("Real-time Reflections", traced and blurred after the
 * composite and blended onto the scene by 0x79367196) are skipped at that blend while these ran,
 * else the world would reflect twice. Its water passes don't read that result.
 */

#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>

#include <include/reshade.hpp>

#include "../ao/ao_full.hpp"
#include "../core/compute_backup.hpp"
#include "../ui/performance.hpp"
#include "../core/previous_positions.hpp"
#include "../core/scene_color.hpp"
#include "../shared.h"

namespace ssr {

using Microsoft::WRL::ComPtr;

struct State {
  // Pipelines on the first D3D11 device (as ao_full, whose constants layout and helpers are used).
  reshade::api::device* device = nullptr;
  reshade::api::pipeline trace = {0u};
  reshade::api::sampler linear_clamp = {0u};  // the trace's filtered scene color fetch (CS s15)
  reshade::api::pipeline resolve = {0u};
  reshade::api::pipeline temporal = {0u};
  reshade::api::pipeline blur_a = {0u};
  reshade::api::pipeline blur_b = {0u};
  reshade::api::pipeline hiz_build = {0u};
  reshade::api::pipeline hiz_downsample = {0u};

  uint32_t width = 0u;
  uint32_t height = 0u;
  // Half res ((width + 1) / 2), ssr_trace's outputs, all r16g16b16a16_float.
  ao_full::Texture traced_color;    // color * confidence, confidence
  ao_full::Texture traced_ray;      // direction (octahedral), hit distance (0 miss, -1 no ray), pdf
  ao_full::Texture traced_surface;  // normal (octahedral), roughness, 1 (0: no reflection)
  // Full res, ssr_resolve's outputs, r16g16b16a16_float.
  ao_full::Texture resolved;          // color * confidence, confidence (after the temporal pass: blur pass A's output)
  ao_full::Texture resolved_surface;  // normal (octahedral), roughness (-1: no reflection), hit distance
  // Full res, ssr_temporal's output and next frame's history: color * confidence, confidence
  // (r16g16b16a16_float) and frames averaged (r16_float). history[history_index] is the latest.
  std::array<ao_full::Texture, 2> history;
  std::array<ao_full::Texture, 2> history_count;
  std::array<ao_full::Texture, 2> tiles;  // r8_uint, one texel per 8x8 pixels: 1 = has a reflection
  uint32_t history_index = 0u;
  ao_full::Texture blurred;  // full res, r16g16b16a16_float: ssr_blur_b's output, read by the composite
  ao_full::Pyramid hiz;      // r32g32_float, half size: Hi-Z levels 1 to 6 (ssr_common.hlsli)
  bool history_written = false;  // the temporal pass wrote history[history_index] this frame
  bool history_valid = false;    // history[history_index] holds last frame's result

  // Traced this frame (main scene composite found, the passes run once per frame).
  bool ran_this_frame = false;
};

inline State state;
inline ShaderInjectData* injection = nullptr;

inline bool Enabled() {
  return injection != nullptr && injection->custom_ssr != 0.f;
}

inline void DestroyTextures(reshade::api::device* device) {
  for (auto* texture : {&state.traced_color, &state.traced_ray, &state.traced_surface, &state.resolved,
                        &state.resolved_surface, &state.history[0], &state.history[1], &state.history_count[0],
                        &state.history_count[1], &state.blurred, &state.tiles[0], &state.tiles[1]}) {
    ao_full::DestroyTexture(device, *texture);
  }
  ao_full::DestroyPyramid(device, state.hiz);
  state.history_written = false;
  state.history_valid = false;
  state.width = 0u;
  state.height = 0u;
}

inline void OnInitDevice(reshade::api::device* device) {
  if (device->get_api() != reshade::api::device_api::d3d11 || state.device != nullptr) return;
  state.device = device;
  state.trace = ao_full::CreateComputePipeline(device, __ssr_trace);
  state.resolve = ao_full::CreateComputePipeline(device, __ssr_resolve);
  state.temporal = ao_full::CreateComputePipeline(device, __ssr_temporal);
  state.blur_a = ao_full::CreateComputePipeline(device, __ssr_blur_a);
  state.blur_b = ao_full::CreateComputePipeline(device, __ssr_blur_b);
  state.hiz_build = ao_full::CreateComputePipeline(device, __ssr_hiz_build);
  state.hiz_downsample = ao_full::CreateComputePipeline(device, __ssr_hiz_downsample);
  device->create_sampler(reshade::api::sampler_desc{}, &state.linear_clamp);
}

inline void OnDestroyDevice(reshade::api::device* device) {
  if (device != state.device) return;
  DestroyTextures(device);
  for (auto* pipeline : {&state.trace, &state.resolve, &state.temporal, &state.blur_a, &state.blur_b,
                         &state.hiz_build, &state.hiz_downsample}) {
    if (pipeline->handle != 0u) device->destroy_pipeline(*pipeline);
  }
  if (state.linear_clamp.handle != 0u) device->destroy_sampler(state.linear_clamp);
  state = {};
}

// Before every background composite: the passes at the first one of the frame whose view positions
// have the scene color's size (not the character window's preview). The caller saves and restores
// the pixel pipeline state.
inline void OnBackgroundCompositeDraw(reshade::api::command_list* cmd_list) {
  if (!Enabled() || state.ran_this_frame || cmd_list->get_device() != state.device) return;
  if (state.trace.handle == 0u || state.resolve.handle == 0u || state.temporal.handle == 0u || state.blur_a.handle == 0u
      || state.blur_b.handle == 0u || state.hiz_build.handle == 0u || state.hiz_downsample.handle == 0u
      || state.linear_clamp.handle == 0u || ao_full::state.constants_layout.handle == 0u) return;
  auto* device = cmd_list->get_device();
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());

  std::array<ID3D11ShaderResourceView*, 11> composite_srvs = {};
  context->PSGetShaderResources(0u, static_cast<UINT>(composite_srvs.size()), composite_srvs.data());
  std::array<ID3D11Buffer*, 2> composite_constants = {};
  context->PSGetConstantBuffers(0u, 2u, composite_constants.data());
  // Owned references from the Get calls, released on every path.
  auto release = [&]() {
    for (auto* view : composite_srvs) {
      if (view != nullptr) view->Release();
    }
    for (auto* buffer : composite_constants) {
      if (buffer != nullptr) buffer->Release();
    }
  };
  ID3D11ShaderResourceView* gbuffer_srv = composite_srvs[5];
  ID3D11ShaderResourceView* gbuffer1_srv = composite_srvs[6];
  ID3D11ShaderResourceView* gbuffer4_srv = composite_srvs[9];
  ID3D11ShaderResourceView* view_position_srv = composite_srvs[10];
  if (gbuffer_srv == nullptr || gbuffer1_srv == nullptr || gbuffer4_srv == nullptr || view_position_srv == nullptr
      || composite_constants[0] == nullptr || composite_constants[1] == nullptr) {
    release();
    return;
  }
  ComPtr<ID3D11Resource> view_position_resource;
  view_position_srv->GetResource(&view_position_resource);
  ComPtr<ID3D11Texture2D> view_position_texture;
  if (FAILED(view_position_resource.As(&view_position_texture))) {
    release();
    return;
  }
  D3D11_TEXTURE2D_DESC desc;
  view_position_texture->GetDesc(&desc);
  auto* radiance_srv = scene_color::ViewFor(desc.Width, desc.Height);
  if (radiance_srv == nullptr) {
    release();
    return;
  }
  scene_color::EnsureMips(context);  // the first frame after switching the reflections on
  if (desc.Width != state.width || desc.Height != state.height) {
    DestroyTextures(device);
    const uint32_t half_width = (desc.Width + 1u) / 2u;
    const uint32_t half_height = (desc.Height + 1u) / 2u;
    constexpr auto kFormat = reshade::api::format::r16g16b16a16_float;
    if (!ao_full::CreateTexture(device, half_width, half_height, kFormat, state.traced_color)
        || !ao_full::CreateTexture(device, half_width, half_height, kFormat, state.traced_ray)
        || !ao_full::CreateTexture(device, half_width, half_height, kFormat, state.traced_surface)
        || !ao_full::CreateTexture(device, desc.Width, desc.Height, kFormat, state.resolved)
        || !ao_full::CreateTexture(device, desc.Width, desc.Height, kFormat, state.resolved_surface)
        || !ao_full::CreateTexture(device, desc.Width, desc.Height, kFormat, state.history[0])
        || !ao_full::CreateTexture(device, desc.Width, desc.Height, kFormat, state.history[1])
        || !ao_full::CreateTexture(device, desc.Width, desc.Height, reshade::api::format::r16_float, state.history_count[0])
        || !ao_full::CreateTexture(device, desc.Width, desc.Height, reshade::api::format::r16_float, state.history_count[1])
        || !ao_full::CreateTexture(device, desc.Width, desc.Height, kFormat, state.blurred)
        || !ao_full::CreateTexture(device, (desc.Width + 7u) / 8u, (desc.Height + 7u) / 8u,
                                   reshade::api::format::r8_uint, state.tiles[0])
        || !ao_full::CreateTexture(device, (desc.Width + 7u) / 8u, (desc.Height + 7u) / 8u,
                                   reshade::api::format::r8_uint, state.tiles[1])
        || !ao_full::CreatePyramid(device, std::max(desc.Width >> 1u, 1u), std::max(desc.Height >> 1u, 1u),
                                   reshade::api::format::r32g32_float, state.hiz)) {
      DestroyTextures(device);
      release();
      return;
    }
    state.width = desc.Width;
    state.height = desc.Height;
  }

  {
    // Compute passes with the composite's constants at b0/b1 (the game's own bindings restored after).
    const ComputeBackup compute_backup(cmd_list);
    BindPixelConstants(cmd_list, 0u, 2u);
    std::optional<performance::Scope> scope(std::in_place, cmd_list, performance::SSR_HIZ);
    // This frame's history pair (latest) gets this frame's tile marks.
    const uint32_t latest = state.history_index ^ 1u;
    constexpr uint32_t kNoTiles[4] = {0u, 0u, 0u, 0u};
    cmd_list->clear_unordered_access_view_uint(state.tiles[latest].uav, kNoTiles);
    // Hi-Z: level 1 from the view positions (and the tile marks), then each level from the one below
    // (UAV first: D3D11 drops an SRV bind of a subresource still bound as UAV).
    ao_full::PushUavs(cmd_list, 0u, {state.hiz.mip_uav[0], state.tiles[latest].uav});
    ao_full::PushSrvs(cmd_list, 0u, {{reinterpret_cast<uint64_t>(view_position_srv)}, {reinterpret_cast<uint64_t>(gbuffer1_srv)}});
    ao_full::Dispatch(cmd_list, state.hiz_build, std::max(state.width >> 1u, 1u), std::max(state.height >> 1u, 1u));
    ao_full::PushUavs(cmd_list, 1u, {{0u}});
    for (uint32_t mip = 1u; mip < ao_full::kPyramidMips; ++mip) {
      ao_full::PushUavs(cmd_list, 0u, {state.hiz.mip_uav[mip]});
      ao_full::PushSrvs(cmd_list, 0u, {state.hiz.mip_srv[mip - 1u]});
      ao_full::Dispatch(cmd_list, state.hiz_downsample, std::max(state.width >> (mip + 1u), 1u),
                        std::max(state.height >> (mip + 1u), 1u));
    }
    ao_full::PushUavs(cmd_list, 0u, {{0u}});

    ID3D11ShaderResourceView* previous_srv = previous_positions::ViewFor(state.width, state.height);
    const auto as_view = [](ID3D11ShaderResourceView* view) {
      return reshade::api::resource_view{reinterpret_cast<uint64_t>(view)};
    };
    scope.reset();
    scope.emplace(cmd_list, performance::SSR_TRACE);
    ao_full::PushSrvs(cmd_list, 0u, {as_view(view_position_srv), as_view(gbuffer_srv), as_view(gbuffer1_srv),
                                     as_view(radiance_srv), as_view(gbuffer4_srv), state.hiz.srv, as_view(previous_srv),
                                     state.tiles[latest].srv});
    ao_full::PushUavs(cmd_list, 0u, {state.traced_color.uav, state.traced_ray.uav, state.traced_surface.uav});
    // s15: a slot the game's compute shaders don't use (bloom and sky occlusion bind theirs there too).
    cmd_list->push_descriptors(reshade::api::shader_stage::compute, reshade::api::pipeline_layout{0u}, 0,
                               reshade::api::descriptor_table_update{{}, 15u, 0, 1, reshade::api::descriptor_type::sampler,
                                                                     &state.linear_clamp});
    ao_full::Dispatch(cmd_list, state.trace, (state.width + 1u) / 2u, (state.height + 1u) / 2u);
    ao_full::PushUavs(cmd_list, 0u, {{0u}, {0u}, {0u}});

    scope.reset();
    scope.emplace(cmd_list, performance::SSR_RESOLVE);
    ao_full::PushSrvs(cmd_list, 0u, {as_view(view_position_srv), state.traced_color.srv, state.traced_ray.srv,
                                     state.traced_surface.srv, as_view(previous_srv), as_view(gbuffer_srv),
                                     as_view(gbuffer1_srv), as_view(gbuffer4_srv), state.tiles[latest].srv});
    ao_full::PushUavs(cmd_list, 0u, {state.resolved.uav, state.resolved_surface.uav});
    ao_full::Dispatch(cmd_list, state.resolve, state.width, state.height);
    ao_full::PushUavs(cmd_list, 0u, {{0u}, {0u}});
    ao_full::PushSrvs(cmd_list, 8u, {{0u}});  // the tile marks (the later passes bind t0 to t7)

    scope.reset();
    scope.emplace(cmd_list, performance::SSR_TEMPORAL);
    // Last frame's history (with its count and tile marks) only if it was written last frame, with
    // last frame's positions.
    const bool history = state.history_valid && previous_srv != nullptr;
    ao_full::PushSrvs(cmd_list, 0u, {as_view(view_position_srv), state.resolved.srv, state.resolved_surface.srv,
                                     history ? state.history[state.history_index].srv : reshade::api::resource_view{0u},
                                     history ? state.history_count[state.history_index].srv : reshade::api::resource_view{0u},
                                     as_view(previous_srv), state.tiles[latest].srv,
                                     history ? state.tiles[state.history_index].srv : reshade::api::resource_view{0u}});
    ao_full::PushUavs(cmd_list, 0u, {state.history[latest].uav, state.history_count[latest].uav});
    ao_full::Dispatch(cmd_list, state.temporal, state.width, state.height);
    ao_full::PushUavs(cmd_list, 0u, {{0u}, {0u}});
    state.history_index = latest;
    state.history_written = true;

    scope.reset();
    scope.emplace(cmd_list, performance::SSR_BLUR);
    ao_full::PushSrvs(cmd_list, 0u, {as_view(view_position_srv), state.history[latest].srv, state.resolved_surface.srv,
                                     state.tiles[latest].srv, {0u}, {0u}, {0u}, {0u}});
    ao_full::PushUavs(cmd_list, 0u, {state.resolved.uav});
    ao_full::Dispatch(cmd_list, state.blur_a, state.width, state.height);
    ao_full::PushUavs(cmd_list, 0u, {{0u}});
    ao_full::PushSrvs(cmd_list, 0u, {as_view(view_position_srv), state.resolved.srv, state.resolved_surface.srv,
                                     state.tiles[latest].srv});
    ao_full::PushUavs(cmd_list, 0u, {state.blurred.uav});
    ao_full::Dispatch(cmd_list, state.blur_b, state.width, state.height);
    ao_full::PushUavs(cmd_list, 0u, {{0u}});
    ao_full::PushSrvs(cmd_list, 0u, {{0u}, {0u}, {0u}, {0u}, {0u}, {0u}, {0u}, {0u}, {0u}});
  }
  release();
  state.ran_this_frame = true;
  scene_color::state.used_this_frame = true;
}

// The mod's reflections were traced this frame (the game's own are skipped then, addon.cpp).
inline bool Ran() {
  return Enabled() && state.ran_this_frame;
}

// The blurred reflection and this frame's tile marks for the composite being drawn (null without a
// trace of its size).
inline std::array<ID3D11ShaderResourceView*, 2> CompositeViews(reshade::api::command_list* cmd_list) {
  if (!Ran() || cmd_list->get_device() != state.device) return {};
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  ComPtr<ID3D11ShaderResourceView> view;
  context->PSGetShaderResources(10u, 1u, &view);
  ComPtr<ID3D11Resource> resource;
  if (view != nullptr) view->GetResource(&resource);
  ComPtr<ID3D11Texture2D> texture;
  if (resource == nullptr || FAILED(resource.As(&texture))) return {};
  D3D11_TEXTURE2D_DESC desc;
  texture->GetDesc(&desc);
  if (desc.Width != state.width || desc.Height != state.height) return {};
  return {reinterpret_cast<ID3D11ShaderResourceView*>(state.blurred.srv.handle),
          reinterpret_cast<ID3D11ShaderResourceView*>(state.tiles[state.history_index].srv.handle)};
}

inline void OnPresent(reshade::api::command_queue*, reshade::api::swapchain*, const reshade::api::rect*,
                      const reshade::api::rect*, uint32_t, const reshade::api::rect*) {
  state.ran_this_frame = false;
  // Next frame averages with this frame's result, only if the passes ran (else another place or time).
  state.history_valid = state.history_written;
  state.history_written = false;
  // Off: free the textures (about 270 MB at 3440x1440).
  if (!Enabled() && state.device != nullptr && state.width != 0u) DestroyTextures(state.device);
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

}  // namespace ssr
