/*
 * Screen space global illumination for FFXIV (bounce light).
 *
 * The game gathers the diffuse light of the sun and all lamps in one buffer
 * (g_SamplerLightDiffuse); the background composite (0x3ED01E99, every frame) and the character
 * composites then multiply it by the material color. The mod adds the bounce light to that buffer
 * right before the background composite, so every surface gets it in its own color without
 * touching the material shaders:
 *   - the light source is the previous frame's scene color (scene_color.hpp), where last frame
 *     saw the same surface (previous_positions.hpp),
 *   - at the first background composite: from its bound view positions (t10), G-buffer normals
 *     (t5) and camera constants (b0/b1, rebound to the compute stage) the half res passes
 *     gi_prepass (position, normal and previous frame's color per texel), gi_main (visibility
 *     bitmask), gi_temporal, gi_spatial_a/b/c (3x3 a-trous, steps 1, 2, 4); then gi_composite adds the result into the light buffer (t3) with ONE + ONE
 *     blending. The caller saves and restores the pixel pipeline state
 *     (D3D11StateBackup unbinds the light buffer as render target before rebinding it at t3).
 * The previous frame already holds last frame's bounce, so the light bounces more than once.
 */

#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>

#include <include/reshade.hpp>

#include "../ao/ao_full.hpp"
#include "../core/compute_backup.hpp"
#include "../core/previous_positions.hpp"
#include "../core/scene_color.hpp"
#include "../shared.h"

namespace gi {

using Microsoft::WRL::ComPtr;

struct State {
  // Pipelines on the first D3D11 device (as ao_full, whose constants layout and helpers are used).
  reshade::api::device* device = nullptr;
  reshade::api::pipeline prepass = {0u};
  reshade::api::pipeline main = {0u};
  reshade::api::pipeline main_auto = {0u};  // auto thickness (GIThicknessMode Auto)
  reshade::api::pipeline temporal = {0u};
  reshade::api::pipeline spatial_a = {0u};
  reshade::api::pipeline spatial_b = {0u};
  reshade::api::pipeline spatial_c = {0u};
  ComPtr<ID3D11VertexShader> vertex_shader;
  ComPtr<ID3D11PixelShader> pixel_shader;
  ComPtr<ID3D11BlendState> blend_add;

  // Half res results; history[current] is written this frame, history[current ^ 1] is last frame's.
  uint32_t width = 0u;
  uint32_t height = 0u;
  ao_full::Texture geometry;  // view position + packed normal
  ao_full::Texture light;     // previous frame's color at the texel
  ao_full::Texture traced;
  ao_full::Texture filtered_a;
  ao_full::Texture filtered_b;
  std::array<ao_full::Texture, 2> history;
  uint32_t current = 0u;
  bool history_valid = false;

  // Render target view of the game's light buffer (kept while the game uses the same texture).
  ComPtr<ID3D11Resource> light_buffer;
  ComPtr<ID3D11RenderTargetView> light_buffer_rtv;

  // The GI ran this frame (main scene composite found). The character window's preview scene
  // (576x960) draws the same composites with its own targets: the passes only run where the view
  // positions have the scene color's size.
  bool ran_this_frame = false;
};

inline State state;
inline ShaderInjectData* injection = nullptr;
// GIThicknessMode (0 Auto, 1 Fixed): picks the main pass pipeline, so it needs no shader data.
inline float thickness_mode = 0.f;

inline bool Enabled() {
  return injection != nullptr && injection->custom_gi != 0.f;
}

inline void DestroyTextures(reshade::api::device* device) {
  ao_full::DestroyTexture(device, state.geometry);
  ao_full::DestroyTexture(device, state.light);
  ao_full::DestroyTexture(device, state.traced);
  ao_full::DestroyTexture(device, state.filtered_a);
  ao_full::DestroyTexture(device, state.filtered_b);
  for (auto& texture : state.history) ao_full::DestroyTexture(device, texture);
  state.width = 0u;
  state.height = 0u;
  state.history_valid = false;
}

inline bool EnsureTextures(reshade::api::device* device, uint32_t width, uint32_t height) {
  if (width == state.width && height == state.height && state.traced.resource.handle != 0u) return true;
  DestroyTextures(device);
  constexpr auto kFormat = reshade::api::format::r16g16b16a16_float;
  // Geometry as integers: position as float bits plus the packed normal (no float rules on the bits).
  const bool ok = ao_full::CreateTexture(device, width, height, reshade::api::format::r32g32b32a32_uint, state.geometry)
                  && ao_full::CreateTexture(device, width, height, kFormat, state.light)
                  && ao_full::CreateTexture(device, width, height, kFormat, state.traced)
                  && ao_full::CreateTexture(device, width, height, kFormat, state.filtered_a)
                  && ao_full::CreateTexture(device, width, height, kFormat, state.filtered_b)
                  && ao_full::CreateTexture(device, width, height, kFormat, state.history[0])
                  && ao_full::CreateTexture(device, width, height, kFormat, state.history[1]);
  if (!ok) {
    DestroyTextures(device);
    return false;
  }
  state.width = width;
  state.height = height;
  return true;
}

inline void OnInitDevice(reshade::api::device* device) {
  if (device->get_api() != reshade::api::device_api::d3d11 || state.device != nullptr) return;
  state.device = device;
  state.prepass = ao_full::CreateComputePipeline(device, __gi_prepass);
  state.main = ao_full::CreateComputePipeline(device, __gi_main);
  state.main_auto = ao_full::CreateComputePipeline(device, __gi_main_auto);
  state.temporal = ao_full::CreateComputePipeline(device, __gi_temporal);
  state.spatial_a = ao_full::CreateComputePipeline(device, __gi_spatial_a);
  state.spatial_b = ao_full::CreateComputePipeline(device, __gi_spatial_b);
  state.spatial_c = ao_full::CreateComputePipeline(device, __gi_spatial_c);

  auto* native = reinterpret_cast<ID3D11Device*>(device->get_native());
  native->CreateVertexShader(__final_vertex_shader.data(), __final_vertex_shader.size(), nullptr, &state.vertex_shader);
  native->CreatePixelShader(__gi_composite.data(), __gi_composite.size(), nullptr, &state.pixel_shader);
  D3D11_BLEND_DESC blend = {};
  blend.RenderTarget[0] = {
      .BlendEnable = TRUE,
      .SrcBlend = D3D11_BLEND_ONE,
      .DestBlend = D3D11_BLEND_ONE,
      .BlendOp = D3D11_BLEND_OP_ADD,
      .SrcBlendAlpha = D3D11_BLEND_ZERO,
      .DestBlendAlpha = D3D11_BLEND_ONE,
      .BlendOpAlpha = D3D11_BLEND_OP_ADD,
      .RenderTargetWriteMask = static_cast<UINT8>(D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE),
  };
  native->CreateBlendState(&blend, &state.blend_add);
}

inline void OnDestroyDevice(reshade::api::device* device) {
  if (device != state.device) return;
  DestroyTextures(device);
  for (auto* pipeline : {&state.prepass, &state.main, &state.main_auto, &state.temporal, &state.spatial_a, &state.spatial_b, &state.spatial_c}) {
    if (pipeline->handle != 0u) device->destroy_pipeline(*pipeline);
  }
  state = {};
}

inline reshade::api::pipeline MainPipeline() {
  return thickness_mode == 0.f ? state.main_auto : state.main;
}

inline bool Ready() {
  return state.prepass.handle != 0u && MainPipeline().handle != 0u && state.temporal.handle != 0u && state.spatial_a.handle != 0u
         && state.spatial_b.handle != 0u && state.spatial_c.handle != 0u && state.vertex_shader != nullptr && state.pixel_shader != nullptr
         && state.blend_add != nullptr && ao_full::state.constants_layout.handle != 0u;
}

// The filtered result of this frame for the tone map's debug view (unbound: none).
inline reshade::api::resource_view DebugView() {
  if (!state.ran_this_frame) return {0u};
  return state.filtered_b.srv;
}

// Before the first background composite of the frame (0x3ED01E99). The caller saves and restores
// the pixel pipeline state around this (render targets, shaders, views, blend).
inline void OnBackgroundCompositeDraw(reshade::api::command_list* cmd_list) {
  if (!Enabled() || cmd_list->get_device() != state.device) return;
  auto* device = cmd_list->get_device();
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  if (state.ran_this_frame || !Ready()) return;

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
  ID3D11ShaderResourceView* light_buffer_srv = composite_srvs[3];
  ID3D11ShaderResourceView* gbuffer_srv = composite_srvs[5];
  ID3D11ShaderResourceView* view_position_srv = composite_srvs[10];
  if (light_buffer_srv == nullptr || gbuffer_srv == nullptr || view_position_srv == nullptr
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
  D3D11_TEXTURE2D_DESC full_desc;
  view_position_texture->GetDesc(&full_desc);
  auto* radiance_srv = scene_color::ViewFor(full_desc.Width, full_desc.Height);
  if (radiance_srv == nullptr || !EnsureTextures(device, (full_desc.Width + 1u) / 2u, (full_desc.Height + 1u) / 2u)) {
    release();
    return;
  }

  ComPtr<ID3D11Resource> light_buffer;
  light_buffer_srv->GetResource(&light_buffer);
  if (light_buffer != state.light_buffer || state.light_buffer_rtv == nullptr) {
    state.light_buffer.Reset();
    state.light_buffer_rtv.Reset();
    D3D11_SHADER_RESOURCE_VIEW_DESC srv_desc;
    light_buffer_srv->GetDesc(&srv_desc);
    D3D11_RENDER_TARGET_VIEW_DESC rtv_desc = {};
    rtv_desc.Format = srv_desc.Format;
    rtv_desc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    ComPtr<ID3D11Device> native;
    context->GetDevice(&native);
    // Kept only with a view: a failed creation is retried at the next frame.
    if (SUCCEEDED(native->CreateRenderTargetView(light_buffer.Get(), &rtv_desc, &state.light_buffer_rtv))) {
      state.light_buffer = light_buffer;
    }
  }
  if (state.light_buffer_rtv == nullptr) {
    release();
    return;
  }

  {
    // Compute passes with the composite's constants at b0/b1 (the game's own bindings restored after).
    const ComputeBackup compute_backup(cmd_list);
    BindPixelConstants(cmd_list, 0u, 2u);
    const reshade::api::resource_view view_position = {reinterpret_cast<uint64_t>(view_position_srv)};
    const reshade::api::resource_view gbuffer = {reinterpret_cast<uint64_t>(gbuffer_srv)};
    const reshade::api::resource_view radiance = {reinterpret_cast<uint64_t>(radiance_srv)};
    const reshade::api::resource_view previous = {
        reinterpret_cast<uint64_t>(previous_positions::ViewFor(full_desc.Width, full_desc.Height))};
    const auto& history_previous = state.history[state.current ^ 1u];
    const auto& history_current = state.history[state.current];

    ao_full::PushSrvs(cmd_list, 0u, {view_position, gbuffer, radiance, previous});
    ao_full::PushUavs(cmd_list, 0u, {state.geometry.uav, state.light.uav});
    ao_full::Dispatch(cmd_list, state.prepass, state.width, state.height);
    ao_full::PushUavs(cmd_list, 0u, {{0u}, {0u}});

    ao_full::PushSrvs(cmd_list, 0u, {state.geometry.srv, state.light.srv, {0u}, {0u}});
    ao_full::PushUavs(cmd_list, 0u, {state.traced.uav});
    ao_full::Dispatch(cmd_list, MainPipeline(), state.width, state.height);
    ao_full::PushUavs(cmd_list, 0u, {{0u}});

    ao_full::PushSrvs(cmd_list, 0u, {state.geometry.srv, state.traced.srv,
                                     (state.history_valid ? history_previous.srv : reshade::api::resource_view{0u})});
    ao_full::PushUavs(cmd_list, 0u, {history_current.uav});
    ao_full::Dispatch(cmd_list, state.temporal, state.width, state.height);
    ao_full::PushUavs(cmd_list, 0u, {{0u}});

    // Spatial: history -> b (step 1) -> a (step 2) -> b (step 4, strength applied; read by the
    // composite and the debug view).
    ao_full::PushSrvs(cmd_list, 0u, {state.geometry.srv, history_current.srv, {0u}});
    ao_full::PushUavs(cmd_list, 0u, {state.filtered_b.uav});
    ao_full::Dispatch(cmd_list, state.spatial_a, state.width, state.height);
    ao_full::PushUavs(cmd_list, 0u, {{0u}});

    ao_full::PushSrvs(cmd_list, 0u, {state.geometry.srv, state.filtered_b.srv, {0u}});
    ao_full::PushUavs(cmd_list, 0u, {state.filtered_a.uav});
    ao_full::Dispatch(cmd_list, state.spatial_b, state.width, state.height);
    ao_full::PushUavs(cmd_list, 0u, {{0u}});

    ao_full::PushSrvs(cmd_list, 0u, {state.geometry.srv, state.filtered_a.srv, {0u}});
    ao_full::PushUavs(cmd_list, 0u, {state.filtered_b.uav});
    ao_full::Dispatch(cmd_list, state.spatial_c, state.width, state.height);
    ao_full::PushUavs(cmd_list, 0u, {{0u}});
  }

  // Into the light buffer: full screen triangle, no depth, additive.
  ComPtr<ID3D11Texture2D> light_texture;
  light_buffer.As(&light_texture);
  D3D11_TEXTURE2D_DESC light_desc;
  light_texture->GetDesc(&light_desc);
  const D3D11_VIEWPORT viewport = {0.f, 0.f, static_cast<float>(light_desc.Width), static_cast<float>(light_desc.Height), 0.f, 1.f};
  auto* filtered_srv = reinterpret_cast<ID3D11ShaderResourceView*>(state.filtered_b.srv.handle);
  auto* geometry_srv = reinterpret_cast<ID3D11ShaderResourceView*>(state.geometry.srv.handle);
  std::array<ID3D11ShaderResourceView*, 4> pixel_srvs = {filtered_srv, view_position_srv, geometry_srv, gbuffer_srv};
  // The composite's views off first (t3 is the light buffer, about to be the render target); the
  // caller restores them after the render target is unbound again.
  const std::array<ID3D11ShaderResourceView*, 11> no_srvs = {};
  context->PSSetShaderResources(0u, static_cast<UINT>(no_srvs.size()), no_srvs.data());
  context->IASetInputLayout(nullptr);
  context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  context->VSSetShader(state.vertex_shader.Get(), nullptr, 0u);
  context->HSSetShader(nullptr, nullptr, 0u);
  context->DSSetShader(nullptr, nullptr, 0u);
  context->GSSetShader(nullptr, nullptr, 0u);
  context->RSSetState(nullptr);
  context->RSSetViewports(1u, &viewport);
  context->OMSetRenderTargets(1u, state.light_buffer_rtv.GetAddressOf(), nullptr);
  context->OMSetDepthStencilState(nullptr, 0u);
  context->OMSetBlendState(state.blend_add.Get(), nullptr, 0xFFFFFFFFu);
  context->PSSetShader(state.pixel_shader.Get(), nullptr, 0u);
  context->PSSetShaderResources(0u, static_cast<UINT>(pixel_srvs.size()), pixel_srvs.data());
  context->Draw(3u, 0u);
  release();
  state.ran_this_frame = true;
  scene_color::state.used_this_frame = true;
}

inline void OnPresent(reshade::api::command_queue*, reshade::api::swapchain*, const reshade::api::rect*,
                      const reshade::api::rect*, uint32_t, const reshade::api::rect*) {
  if (state.ran_this_frame) {
    state.current ^= 1u;
    state.history_valid = true;
  } else {
    state.history_valid = false;
  }
  if (!Enabled()) {
    // Off: free the textures (about 100 MB at 3440x1440) and let go of the game's light buffer.
    if (state.device != nullptr && state.width != 0u) DestroyTextures(state.device);
    state.light_buffer_rtv.Reset();
    state.light_buffer.Reset();
  }
  state.ran_this_frame = false;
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

}  // namespace gi
