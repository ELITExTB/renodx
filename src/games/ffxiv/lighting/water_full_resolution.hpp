/*
 * The water reflections (water_reflections.hpp) at full resolution: trace and mix go into the mod's own textures
 * instead of the game's halves, and the surface shaders get the own map wherever the game binds its one. They
 * read it by normalized uv, its size is free. The game's blur stays at half resolution and reads the full trace.
 *
 * The game's mask has marked the visible water in the stencil of its half depth buffer. Here a copy of the scene's depth
 * does that: the water is tested against it and writes it, the nearest stays.
 *
 * The game binds everything anew behind its trace pass (all traces), so its draws only need the targets set once.
 */

#pragma once

#include <Windows.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <atomic>
#include <cstring>

#include <include/reshade.hpp>

namespace water_full_resolution {

using Microsoft::WRL::ComPtr;

inline float setting_enabled = 1.f;

// What a redirected draw changes, to put it back.
struct PassState {
  ComPtr<ID3D11RenderTargetView> color;
  ComPtr<ID3D11DepthStencilView> depth;
  D3D11_VIEWPORT viewport = {};
  D3D11_RECT scissor = {};
  ComPtr<ID3D11DepthStencilState> depth_state;
  UINT stencil_reference = 0u;
  std::array<ComPtr<ID3D11ShaderResourceView>, 2> views;  // t0, t1
};

struct State {
  ID3D11Device* device = nullptr;
  D3D11_TEXTURE2D_DESC depth_desc = {};
  ComPtr<ID3D11RenderTargetView> trace_target;
  ComPtr<ID3D11ShaderResourceView> trace;
  ComPtr<ID3D11RenderTargetView> map_target;
  ComPtr<ID3D11ShaderResourceView> map;
  ComPtr<ID3D11Texture2D> depth;
  ComPtr<ID3D11DepthStencilView> depth_view;
  ComPtr<ID3D11DepthStencilState> depth_test;
};
inline State state;

struct Scene {
  const void* context = nullptr;  // null: none, or the setting is off
  PassState targets;              // the scene's own
  ComPtr<ID3D11ShaderResourceView> color;
  ComPtr<ID3D11Resource> game_map;
  bool has_trace = false;
  bool is_blurred = false;
};
inline Scene scene;
inline PassState redirected;  // during a redirected draw of the mix or behind it, else empty

// From the mix to the tone map: where the surfaces get the own map. Every bind asks for it, other contexts and threads
// too.
inline std::atomic<const void*> map_context = nullptr;

inline PassState GetPassState(ID3D11DeviceContext* context) {
  PassState pass;
  context->OMGetRenderTargets(1u, &pass.color, &pass.depth);
  UINT count = 1u;
  context->RSGetViewports(&count, &pass.viewport);
  count = 1u;
  context->RSGetScissorRects(&count, &pass.scissor);
  context->OMGetDepthStencilState(&pass.depth_state, &pass.stencil_reference);
  context->PSGetShaderResources(0u, 1u, &pass.views[0]);
  context->PSGetShaderResources(1u, 1u, &pass.views[1]);
  return pass;
}

inline void SetPassState(ID3D11DeviceContext* context, const PassState& pass) {
  // The targets first and last: D3D11 drops a bind of a texture that is still on the other side.
  context->OMSetRenderTargets(0u, nullptr, nullptr);
  context->PSSetShaderResources(0u, 1u, pass.views[0].GetAddressOf());
  context->PSSetShaderResources(1u, 1u, pass.views[1].GetAddressOf());
  context->OMSetRenderTargets(1u, pass.color.GetAddressOf(), pass.depth.Get());
  context->RSSetViewports(1u, &pass.viewport);
  context->RSSetScissorRects(1u, &pass.scissor);
  context->OMSetDepthStencilState(pass.depth_state.Get(), pass.stencil_reference);
}

inline void EndScene() {
  map_context = nullptr;
  scene = {};
}

// Before the background composite: the scene's targets are bound, without the water.
inline void BeginScene(ID3D11DeviceContext* context, bool has_reflections) {
  EndScene();
  if (!has_reflections || setting_enabled == 0.f) {
    state = {};
    return;
  }
  scene.targets = GetPassState(context);
  if (scene.targets.color == nullptr || scene.targets.depth == nullptr) {
    scene = {};
    return;
  }
  scene.context = context;
}

// The textures are made with the first water. False: the reflections stay at half resolution.
inline bool CreateTextures(ID3D11Device* device, const D3D11_TEXTURE2D_DESC& scene_depth_desc) {
  state = {.device = device, .depth_desc = scene_depth_desc};
  const D3D11_TEXTURE2D_DESC color_desc = {
      .Width = scene_depth_desc.Width,
      .Height = scene_depth_desc.Height,
      .MipLevels = 1u,
      .ArraySize = 1u,
      .Format = DXGI_FORMAT_R16G16B16A16_FLOAT,
      .SampleDesc = {.Count = 1u},
      .BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET,
  };
  const auto create_color = [&](ComPtr<ID3D11RenderTargetView>* target, ComPtr<ID3D11ShaderResourceView>* view) {
    ComPtr<ID3D11Texture2D> texture;
    return SUCCEEDED(device->CreateTexture2D(&color_desc, nullptr, &texture))
           && SUCCEEDED(device->CreateRenderTargetView(texture.Get(), nullptr, target->ReleaseAndGetAddressOf()))
           && SUCCEEDED(device->CreateShaderResourceView(texture.Get(), nullptr, view->ReleaseAndGetAddressOf()));
  };
  D3D11_TEXTURE2D_DESC depth_desc = scene_depth_desc;
  depth_desc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
  depth_desc.MiscFlags = 0u;
  D3D11_DEPTH_STENCIL_VIEW_DESC depth_view_desc;
  scene.targets.depth->GetDesc(&depth_view_desc);
  depth_view_desc.Flags = 0u;
  const D3D11_DEPTH_STENCIL_DESC depth_test_desc = {
      .DepthEnable = TRUE,
      .DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL,
      .DepthFunc = D3D11_COMPARISON_GREATER_EQUAL,  // reversed depth
  };
  return create_color(&state.trace_target, &state.trace) && create_color(&state.map_target, &state.map)
         && SUCCEEDED(device->CreateTexture2D(&depth_desc, nullptr, &state.depth))
         && SUCCEEDED(device->CreateDepthStencilView(state.depth.Get(), &depth_view_desc, &state.depth_view))
         && SUCCEEDED(device->CreateDepthStencilState(&depth_test_desc, &state.depth_test));
}

inline void BindTrace(ID3D11DeviceContext* context, ID3D11RenderTargetView* target) {
  context->OMSetRenderTargets(1u, &target, state.depth_view.Get());
  context->RSSetViewports(1u, &scene.targets.viewport);
  context->RSSetScissorRects(1u, &scene.targets.scissor);
  context->OMSetDepthStencilState(state.depth_test.Get(), 0u);
  context->PSSetShaderResources(1u, 1u, scene.color.GetAddressOf());  // the game reads a half resolution copy
}

// Before the first trace or, if all of the water is late, the mix. False: the chain stays the game's.
inline bool PrepareTrace(ID3D11DeviceContext* context) {
  if (scene.context != context) return false;
  if (scene.has_trace) return true;
  ComPtr<ID3D11Device> device;
  context->GetDevice(&device);
  ComPtr<ID3D11Resource> scene_depth;
  scene.targets.depth->GetResource(&scene_depth);
  ComPtr<ID3D11Texture2D> scene_depth_texture;
  scene_depth.As(&scene_depth_texture);
  D3D11_TEXTURE2D_DESC desc;
  scene_depth_texture->GetDesc(&desc);
  ComPtr<ID3D11Resource> scene_color;
  scene.targets.color->GetResource(&scene_color);
  D3D11_RENDER_TARGET_VIEW_DESC scene_color_desc;
  scene.targets.color->GetDesc(&scene_color_desc);
  const D3D11_SHADER_RESOURCE_VIEW_DESC color_desc = {
      .Format = scene_color_desc.Format,
      .ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D,
      .Texture2D = {.MostDetailedMip = 0u, .MipLevels = 1u},
  };
  const bool has_textures = (state.device == device.Get()
                             && std::memcmp(&state.depth_desc, &desc, sizeof(desc)) == 0);
  if ((!has_textures && !CreateTextures(device.Get(), desc))
      || FAILED(device->CreateShaderResourceView(scene_color.Get(), &color_desc, &scene.color))) {
    state = {};
    EndScene();
    return false;
  }
  constexpr std::array<float, 4> NOTHING = {};
  context->ClearRenderTargetView(state.trace_target.Get(), NOTHING.data());
  context->ClearRenderTargetView(state.map_target.Get(), NOTHING.data());
  context->CopyResource(state.depth.Get(), scene_depth.Get());
  scene.has_trace = true;
  return true;
}

// False: the draw stays the game's.
inline bool OnTraceDraw(ID3D11DeviceContext* context) {
  if (!PrepareTrace(context)) return false;
  if (map_context == context) {
    redirected = GetPassState(context);
    BindTrace(context, state.map_target.Get());
    return true;
  }
  ComPtr<ID3D11RenderTargetView> target;
  context->OMGetRenderTargets(1u, &target, nullptr);
  if (target != state.trace_target) {
    BindTrace(context, state.trace_target.Get());
  }
  return true;
}

// The first blur reads the trace: halved by its bilinear taps between the pixels.
inline bool OnBlurDraw(reshade::api::command_list* cmd_list) {
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  if (scene.context != context || !scene.has_trace || scene.is_blurred) return true;
  context->PSSetShaderResources(0u, 1u, state.trace.GetAddressOf());
  scene.is_blurred = true;
  return true;
}

inline bool OnMixDraw(reshade::api::command_list* cmd_list) {
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  if (!PrepareTrace(context)) return true;
  redirected = GetPassState(context);
  context->OMSetRenderTargets(1u, state.map_target.GetAddressOf(), nullptr);
  context->RSSetViewports(1u, &scene.targets.viewport);
  context->RSSetScissorRects(1u, &scene.targets.scissor);
  context->OMSetDepthStencilState(nullptr, 0u);
  context->PSSetShaderResources(0u, 1u, state.trace.GetAddressOf());
  if (redirected.color != nullptr) {
    redirected.color->GetResource(&scene.game_map);
  }
  map_context = context;
  return true;
}

// Behind the mix and the draws that go over it. False: the draw was the game's.
inline bool OnDrawn(ID3D11DeviceContext* context) {
  if (map_context != context) return false;
  SetPassState(context, redirected);
  redirected = {};
  return true;
}

inline void OnPushDescriptors(reshade::api::command_list* cmd_list, reshade::api::shader_stage stages,
                              reshade::api::pipeline_layout, uint32_t,
                              const reshade::api::descriptor_table_update& update) {
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  if (map_context != context || update.type != reshade::api::descriptor_type::shader_resource_view) return;
  if ((static_cast<uint32_t>(stages) & static_cast<uint32_t>(reshade::api::shader_stage::pixel)) == 0u) return;
  auto* device = cmd_list->get_device();
  const auto* views = static_cast<const reshade::api::resource_view*>(update.descriptors);
  for (uint32_t i = 0u; i < update.count; ++i) {
    if (views[i].handle == 0u) continue;
    if (device->get_resource_from_view(views[i]).handle != reinterpret_cast<uint64_t>(scene.game_map.Get())) continue;
    context->PSSetShaderResources(update.binding + i, 1u, state.map.GetAddressOf());
  }
}

inline void OnDestroyDevice(reshade::api::device* device) {
  const auto* destroyed = reinterpret_cast<ID3D11Device*>(device->get_native());
  // A scene holds the game's targets before there are textures, and without water there are none.
  ComPtr<ID3D11Device> scene_device;
  if (scene.targets.color != nullptr) {
    scene.targets.color->GetDevice(&scene_device);
  }
  if (scene_device.Get() == destroyed) {
    EndScene();
  }
  if (state.device == destroyed) {
    state = {};
  }
}

inline void Use(DWORD fdw_reason) {
  switch (fdw_reason) {
    case DLL_PROCESS_ATTACH:
      reshade::register_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      reshade::register_event<reshade::addon_event::push_descriptors>(OnPushDescriptors);
      break;
    case DLL_PROCESS_DETACH:
      reshade::unregister_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      reshade::unregister_event<reshade::addon_event::push_descriptors>(OnPushDescriptors);
      break;
  }
}

}  // namespace water_full_resolution
