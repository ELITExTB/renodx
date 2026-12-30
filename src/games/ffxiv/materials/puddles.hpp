/*
 * Rain puddles: a pass over the finished G-buffer, before anything reads it (AO, lights, reflections),
 * so it covers every ground without touching the 5232 background materials.
 *
 * Behind the game's velocity pass 0x4C699FFE, the first pass after the G-buffer:
 *   - puddles_cover (compute) keeps the roof heights in a map fixed in the world, from the top down
 *     height map of the sky occlusion (last frame's, with its camera; without Sky Occlusion only the
 *     game's baked sky visibility keeps covered ground dry),
 *   - puddles_ground and puddles_flatness (compute) keep the height of the ground on screen and how level
 *     it is in two more of them: measured around each pixel, the puddles moved with the view and showed
 *     the outlines of characters,
 *   - puddles_mask (compute) finds the puddles from the game's wetness (G-buffer 1 .w), and the ground
 *     under roofs from these maps,
 *   - puddles_apply blends them into G-buffer 0, 1, 2 and 4 in one draw.
 * Behind the game's depth copy 0xC47369C6 that follows the water, puddles_water (compute) keeps the height
 * of the water in another map: no puddles on the ground below it.
 * The G-buffer is the one last frame's background composite read (PS t5-t9): there the views are the
 * ones really bound, also with the swap chain mod's cloned targets (HDR10).
 */

#pragma once

#include <Windows.h>

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>

#include <include/reshade.hpp>

#include <embed/shaders.h>

#include "../../../utils/state.hpp"
#include "../ao/ao_full.hpp"
#include "../ao/sky_occlusion.hpp"
#include "../core/compute_backup.hpp"
#include "../core/d3d11_state_backup.hpp"
#include "../shared.h"

namespace puddles {

using Microsoft::WRL::ComPtr;

// PS slots of the composite's G-buffer 0, 1, 2 and 4: the ones puddles_apply writes, in its order.
inline constexpr std::array<UINT, 4> COMPOSITE_SLOTS = {5u, 6u, 7u, 9u};
inline constexpr uint32_t WORLD_MAP_SIZE = 512u;  // puddles_common.hlsli
inline constexpr uint32_t MAX_IDLE_PRESENTS = 8u;  // without the scene, other windows count too
inline constexpr float WATER_ROUGHNESS = 0.04f;  // below SSR_MIRROR_ROUGHNESS (ssr_common.hlsli)

struct State {
  reshade::api::device* device = nullptr;  // first D3D11 device, see ao_full::State
  reshade::api::pipeline cover_pass = {0u};
  reshade::api::pipeline ground_pass = {0u};
  reshade::api::pipeline flatness_pass = {0u};
  reshade::api::pipeline mask_pass = {0u};
  reshade::api::pipeline water_pass = {0u};
  ComPtr<ID3D11VertexShader> vertex_shader;
  ComPtr<ID3D11PixelShader> pixel_shader;
  ComPtr<ID3D11BlendState> blend;

  std::array<ComPtr<ID3D11ShaderResourceView>, COMPOSITE_SLOTS.size()> gbuffer;
  std::array<ComPtr<ID3D11RenderTargetView>, COMPOSITE_SLOTS.size()> gbuffer_targets;

  ao_full::Texture cover_height;
  ao_full::Texture cover_tile;
  ao_full::Texture ground;
  ao_full::Texture flatness;
  ao_full::Texture water;
  ao_full::Texture mask;
  // This frame's, from the velocity pass to the water pass.
  ComPtr<ID3D11ShaderResourceView> scene_depth;
  std::array<ComPtr<ID3D11Buffer>, 2> scene_constants;
  uint32_t width = 0u;  // of the scene (velocity buffer) and the mask
  uint32_t height = 0u;
  uint32_t idle_presents = 0u;  // since the last scene
  bool ran_this_frame = false;
};

inline State state;
inline ShaderInjectData* injection = nullptr;
inline float setting_enabled = 0.f;

inline bool Enabled() {
  return setting_enabled != 0.f;
}

// This frame's mask for the debug view (unbound: none).
inline reshade::api::resource_view DebugView() {
  if (!state.ran_this_frame) return {0u};
  return state.mask.srv;
}

inline void ReleaseTextures(reshade::api::device* device) {
  state.gbuffer = {};
  state.gbuffer_targets = {};
  state.scene_depth.Reset();
  state.scene_constants = {};
  ao_full::DestroyTexture(device, state.cover_height);
  ao_full::DestroyTexture(device, state.cover_tile);
  ao_full::DestroyTexture(device, state.ground);
  ao_full::DestroyTexture(device, state.flatness);
  ao_full::DestroyTexture(device, state.water);
  ao_full::DestroyTexture(device, state.mask);
  state.width = 0u;
  state.height = 0u;
  state.ran_this_frame = false;
}

// Remembers the scene's G-buffer for the next frame. The character window's preview draws the same
// composite with its own, smaller one.
inline void OnBackgroundCompositeDraw(reshade::api::command_list* cmd_list) {
  if (!Enabled() || cmd_list->get_device() != state.device) return;
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  std::array<ComPtr<ID3D11ShaderResourceView>, COMPOSITE_SLOTS.size()> views;
  for (size_t i = 0u; i < views.size(); ++i) {
    context->PSGetShaderResources(COMPOSITE_SLOTS[i], 1u, &views[i]);
    if (views[i] == nullptr) return;
  }
  if (views == state.gbuffer) return;

  ComPtr<ID3D11Device> device;
  context->GetDevice(&device);
  std::array<ComPtr<ID3D11RenderTargetView>, COMPOSITE_SLOTS.size()> targets;
  for (size_t i = 0u; i < views.size(); ++i) {
    ComPtr<ID3D11Resource> resource;
    views[i]->GetResource(&resource);
    ComPtr<ID3D11Texture2D> texture;
    if (FAILED(resource.As(&texture))) return;
    D3D11_TEXTURE2D_DESC desc;
    texture->GetDesc(&desc);
    if (desc.Width != state.width || desc.Height != state.height) return;
    D3D11_SHADER_RESOURCE_VIEW_DESC view_desc;
    views[i]->GetDesc(&view_desc);
    const D3D11_RENDER_TARGET_VIEW_DESC target_desc = {
        .Format = view_desc.Format,
        .ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D,
    };
    if (FAILED(device->CreateRenderTargetView(resource.Get(), &target_desc, &targets[i]))) return;
  }
  state.gbuffer = std::move(views);
  state.gbuffer_targets = std::move(targets);
}

// Behind the game's velocity pass 0x4C699FFE: camera (b0), screen size (b1), depth (t0) and the
// velocity buffer (u0) are still bound.
inline void OnVelocityPassDrawn(reshade::api::command_list* cmd_list) {
  if (!Enabled() || cmd_list->get_device() != state.device || state.ran_this_frame) return;
  if (state.cover_pass.handle == 0u || state.ground_pass.handle == 0u || state.flatness_pass.handle == 0u
      || state.mask_pass.handle == 0u || state.water_pass.handle == 0u || state.vertex_shader == nullptr
      || state.pixel_shader == nullptr || state.blend == nullptr || ao_full::state.constants_layout.handle == 0u) {
    return;
  }
  auto* device = cmd_list->get_device();
  const auto velocity = renodx::utils::state::GetBoundResourceView(
      cmd_list, reshade::api::shader_stage::compute, reshade::api::descriptor_type::unordered_access_view, 0u);
  if (velocity.handle == 0u) return;
  const auto desc = device->get_resource_desc(device->get_resource_from_view(velocity));
  if (desc.texture.width != state.width || desc.texture.height != state.height) {
    ReleaseTextures(device);
    if (!ao_full::CreateTexture(device, desc.texture.width, desc.texture.height, reshade::api::format::r8g8b8a8_unorm,
                                state.mask)
        || !ao_full::CreateTexture(device, WORLD_MAP_SIZE, WORLD_MAP_SIZE, reshade::api::format::r32_uint, state.ground)
        || !ao_full::CreateTexture(device, WORLD_MAP_SIZE, WORLD_MAP_SIZE, reshade::api::format::r32_uint,
                                   state.flatness)
        || !ao_full::CreateTexture(device, WORLD_MAP_SIZE, WORLD_MAP_SIZE, reshade::api::format::r32_uint, state.water)) {
      ReleaseTextures(device);
      return;
    }
    state.width = desc.texture.width;
    state.height = desc.texture.height;
    state.idle_presents = MAX_IDLE_PRESENTS;  // clears the new maps
  }
  if (state.gbuffer_targets[0] == nullptr) return;  // from this frame's composite on

  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  // The game's bindings back at the end, also behind the draw: binding the G-buffer as render targets
  // takes it off the compute slots the game reads it at.
  const ComputeBackup compute_backup(cmd_list);
  context->CSGetShaderResources(0u, 1u, state.scene_depth.ReleaseAndGetAddressOf());
  context->CSGetConstantBuffers(0u, 1u, state.scene_constants[0].ReleaseAndGetAddressOf());
  context->CSGetConstantBuffers(1u, 1u, state.scene_constants[1].ReleaseAndGetAddressOf());
  {
    auto to_view = [](const ComPtr<ID3D11ShaderResourceView>& view) {
      return reshade::api::resource_view{reinterpret_cast<uint64_t>(view.Get())};
    };
    const bool use_cover = injection->custom_puddle_dry != 0.f && sky_occlusion::HeightMapReady();
    if (use_cover && state.cover_tile.uav.handle == 0u) {
      ao_full::CreateTexture(device, WORLD_MAP_SIZE, WORLD_MAP_SIZE, reshade::api::format::r32_float, state.cover_height);
      ao_full::CreateTexture(device, WORLD_MAP_SIZE, WORLD_MAP_SIZE, reshade::api::format::r32_uint, state.cover_tile);
    }
    if (!use_cover || state.cover_height.uav.handle == 0u || state.cover_tile.uav.handle == 0u) {
      // Also after a loading screen, when no height map was built: the next zone has other roofs.
      ao_full::DestroyTexture(device, state.cover_height);
      ao_full::DestroyTexture(device, state.cover_tile);
    } else {
      ao_full::PushSrvs(cmd_list, 20u, {sky_occlusion::state.sky_data_srv, sky_occlusion::state.near_map.srv});
      ao_full::PushUavs(cmd_list, 0u, {state.cover_height.uav, state.cover_tile.uav});
      ao_full::Dispatch(cmd_list, state.cover_pass, WORLD_MAP_SIZE, WORLD_MAP_SIZE);
      ao_full::PushUavs(cmd_list, 0u, {{0u}, {0u}});
    }
    if (state.idle_presents >= MAX_IDLE_PRESENTS) {
      // Behind a loading screen: another zone.
      // Ground and water map.
      constexpr std::array<uint32_t, 4> GROUND_EMPTY = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
      constexpr std::array<uint32_t, 4> FLATNESS_EMPTY = {};
      cmd_list->clear_unordered_access_view_uint(state.ground.uav, GROUND_EMPTY.data());
      cmd_list->clear_unordered_access_view_uint(state.water.uav, GROUND_EMPTY.data());
      cmd_list->clear_unordered_access_view_uint(state.flatness.uav, FLATNESS_EMPTY.data());
    }
    state.idle_presents = 0u;
    ao_full::PushSrvs(cmd_list, 20u, {to_view(state.gbuffer[0]), {0u}});
    ao_full::PushUavs(cmd_list, 0u, {state.ground.uav, state.flatness.uav});
    ao_full::Dispatch(cmd_list, state.ground_pass, (state.width + 3u) / 4u, (state.height + 3u) / 4u);
    ao_full::Dispatch(cmd_list, state.flatness_pass, WORLD_MAP_SIZE, WORLD_MAP_SIZE);
    ao_full::PushUavs(cmd_list, 0u, {{0u}, {0u}});
    ao_full::PushSrvs(cmd_list, 21u, {to_view(state.gbuffer[1]), to_view(state.gbuffer[3]), state.cover_height.srv,
                                      state.cover_tile.srv, state.flatness.srv, state.water.srv});
    ao_full::PushUavs(cmd_list, 0u, {state.mask.uav});
    ao_full::Dispatch(cmd_list, state.mask_pass, state.width, state.height);
    ao_full::PushUavs(cmd_list, 0u, {{0u}});
    ao_full::PushSrvs(cmd_list, 20u, {{0u}, {0u}, {0u}, {0u}, {0u}, {0u}, {0u}});
  }

  const D3D11StateBackup state_backup(context);
  const D3D11_VIEWPORT viewport = {0.f, 0.f, static_cast<float>(state.width), static_cast<float>(state.height), 0.f, 1.f};
  std::array<ID3D11RenderTargetView*, COMPOSITE_SLOTS.size()> targets;
  for (size_t i = 0u; i < targets.size(); ++i) {
    targets[i] = state.gbuffer_targets[i].Get();
  }
  auto* mask = reinterpret_cast<ID3D11ShaderResourceView*>(state.mask.srv.handle);
  const std::array<float, 4> blend_factor = {WATER_ROUGHNESS, WATER_ROUGHNESS, WATER_ROUGHNESS, WATER_ROUGHNESS};
  context->IASetInputLayout(nullptr);
  context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  context->VSSetShader(state.vertex_shader.Get(), nullptr, 0u);
  context->HSSetShader(nullptr, nullptr, 0u);
  context->DSSetShader(nullptr, nullptr, 0u);
  context->GSSetShader(nullptr, nullptr, 0u);
  context->RSSetState(nullptr);
  context->RSSetViewports(1u, &viewport);
  context->OMSetRenderTargets(static_cast<UINT>(targets.size()), targets.data(), nullptr);
  context->OMSetDepthStencilState(nullptr, 0u);
  context->OMSetBlendState(state.blend.Get(), blend_factor.data(), 0xFFFFFFFFu);
  context->PSSetShader(state.pixel_shader.Get(), nullptr, 0u);
  context->PSSetShaderResources(0u, 1u, &mask);
  context->Draw(3u, 0u);
  state.ran_this_frame = true;
}

// Behind the game's depth copies 0xC47369C6. Three a frame: twice the scene, then the scene with the water
// drawn over it, before hair and glass.
inline void OnDepthCopyDrawn(reshade::api::command_list* cmd_list) {
  if (!Enabled() || cmd_list->get_device() != state.device || !state.ran_this_frame || state.scene_depth == nullptr) return;
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  ComPtr<ID3D11ShaderResourceView> water_depth;
  context->PSGetShaderResources(0u, 1u, &water_depth);
  if (water_depth == nullptr) return;
  ComPtr<ID3D11Resource> source;
  ComPtr<ID3D11Resource> scene;
  water_depth->GetResource(&source);
  state.scene_depth->GetResource(&scene);
  if (source == scene) return;
  ComPtr<ID3D11Texture2D> source_texture;
  ComPtr<ID3D11Texture2D> scene_texture;
  if (FAILED(source.As(&source_texture)) || FAILED(scene.As(&scene_texture))) return;
  D3D11_TEXTURE2D_DESC source_desc;
  D3D11_TEXTURE2D_DESC scene_desc;
  source_texture->GetDesc(&source_desc);
  scene_texture->GetDesc(&scene_desc);
  if (source_desc.Width != scene_desc.Width || source_desc.Height != scene_desc.Height) return;  // character window

  const ComputeBackup compute_backup(cmd_list);
  context->CSSetConstantBuffers(0u, 1u, state.scene_constants[0].GetAddressOf());
  context->CSSetConstantBuffers(1u, 1u, state.scene_constants[1].GetAddressOf());
  context->CSSetShaderResources(0u, 1u, water_depth.GetAddressOf());
  context->CSSetShaderResources(21u, 1u, state.scene_depth.GetAddressOf());
  ao_full::PushUavs(cmd_list, 0u, {state.water.uav});
  ao_full::Dispatch(cmd_list, state.water_pass, (state.width + 1u) / 2u, (state.height + 1u) / 2u);
  ao_full::PushUavs(cmd_list, 0u, {{0u}});
  ao_full::PushSrvs(cmd_list, 21u, {{0u}});
  state.scene_depth.Reset();
  state.scene_constants = {};
}

inline void OnPresent(reshade::api::command_queue*, reshade::api::swapchain*, const reshade::api::rect*,
                      const reshade::api::rect*, uint32_t, const reshade::api::rect*) {
  state.ran_this_frame = false;
  if (state.idle_presents < MAX_IDLE_PRESENTS) {
    ++state.idle_presents;
  }
  if (!Enabled() && state.width != 0u) {
    ReleaseTextures(state.device);
  }
}

inline void OnInitDevice(reshade::api::device* device) {
  if (device->get_api() != reshade::api::device_api::d3d11 || state.device != nullptr) return;
  state.device = device;
  state.cover_pass = ao_full::CreateComputePipeline(device, __puddles_cover);
  state.ground_pass = ao_full::CreateComputePipeline(device, __puddles_ground);
  state.flatness_pass = ao_full::CreateComputePipeline(device, __puddles_flatness);
  state.mask_pass = ao_full::CreateComputePipeline(device, __puddles_mask);
  state.water_pass = ao_full::CreateComputePipeline(device, __puddles_water);

  auto* native = reinterpret_cast<ID3D11Device*>(device->get_native());
  native->CreateVertexShader(__final_vertex_shader.data(), __final_vertex_shader.size(), nullptr, &state.vertex_shader);
  native->CreatePixelShader(__puddles_apply.data(), __puddles_apply.size(), nullptr, &state.pixel_shader);

  constexpr auto COLOR = static_cast<UINT8>(D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN
                                            | D3D11_COLOR_WRITE_ENABLE_BLUE);
  const D3D11_RENDER_TARGET_BLEND_DESC blend_normal = {
      .BlendEnable = TRUE,
      .SrcBlend = D3D11_BLEND_SRC_ALPHA,
      .DestBlend = D3D11_BLEND_INV_SRC_ALPHA,
      .BlendOp = D3D11_BLEND_OP_ADD,
      .SrcBlendAlpha = D3D11_BLEND_ZERO,
      .DestBlendAlpha = D3D11_BLEND_ONE,
      .BlendOpAlpha = D3D11_BLEND_OP_ADD,
      .RenderTargetWriteMask = COLOR,
  };
  // Roughness (.y) to the blend factor by the share in the color, wetness (.w) scaled by 1 - alpha.
  const D3D11_RENDER_TARGET_BLEND_DESC blend_material = {
      .BlendEnable = TRUE,
      .SrcBlend = D3D11_BLEND_BLEND_FACTOR,
      .DestBlend = D3D11_BLEND_INV_SRC_COLOR,
      .BlendOp = D3D11_BLEND_OP_ADD,
      .SrcBlendAlpha = D3D11_BLEND_ZERO,
      .DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA,
      .BlendOpAlpha = D3D11_BLEND_OP_ADD,
      .RenderTargetWriteMask = static_cast<UINT8>(D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_ALPHA),
  };
  const D3D11_RENDER_TARGET_BLEND_DESC blend_albedo = {
      .BlendEnable = TRUE,
      .SrcBlend = D3D11_BLEND_ZERO,
      .DestBlend = D3D11_BLEND_INV_SRC_ALPHA,
      .BlendOp = D3D11_BLEND_OP_ADD,
      .SrcBlendAlpha = D3D11_BLEND_ZERO,
      .DestBlendAlpha = D3D11_BLEND_ONE,
      .BlendOpAlpha = D3D11_BLEND_OP_ADD,
      .RenderTargetWriteMask = COLOR,
  };
  const D3D11_BLEND_DESC blend = {
      .IndependentBlendEnable = TRUE,
      .RenderTarget = {blend_normal, blend_material, blend_albedo, blend_normal},
  };
  native->CreateBlendState(&blend, &state.blend);
}

inline void OnDestroyDevice(reshade::api::device* device) {
  if (device != state.device) return;
  ReleaseTextures(device);
  for (const auto pipeline : {state.cover_pass, state.ground_pass, state.flatness_pass, state.mask_pass, state.water_pass}) {
    if (pipeline.handle != 0u) {
      device->destroy_pipeline(pipeline);
    }
  }
  state = {};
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

}  // namespace puddles
