/*
 * Light shafts of the sun and the moon (Light Shafts).
 *
 * The game computes every frame, right before its fog, which parts of the air in front of the camera the sun reaches:
 * 0x2C139559 (compute) writes a 240x96x128 volume from the shadow cascades and last frame's volume, 0xDF1B2974 blurs
 * it back into the latter, which is the one taken here. A third pass (0x1A231D9C) would add it up for the fog draw,
 * but ran in none of 54 traces: the game shows nothing of it.
 * Behind the fog draw light_shafts_integrate adds the lit air up along the view, and light_shafts puts its light over
 * the scene. What the game draws later (hair, glass, effects) gets none. The light comes from the sun light draw,
 * without one there are no shafts.
 */

#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <format>
#include <utility>

#include <include/reshade.hpp>

#include <embed/shaders.h>

#include "../ao/ao_full.hpp"
#include "../core/compute_backup.hpp"
#include "../core/copy_constants.hpp"
#include "../core/d3d11_state_backup.hpp"
#include "../materials/puddles.hpp"
#include "../shared.h"
#include "../ui/performance.hpp"
#include "./fog.hpp"

namespace light_shafts {

using Microsoft::WRL::ComPtr;

inline constexpr UINT REGISTER_BYTES = 16u;

// Registers of the copied constants, light_shafts_common.hlsli SHAFT_*. The fog's only for the log.
enum Constant : UINT {
  INVERSE_VIEW = 0u,
  LIGHT = 3u,
  SCENE_SCALE = 5u,
  VOLUME = 6u,
  FOG = 7u,
  HEIGHT_FOG = 13u,
  CONSTANT_COUNT = 16u,
};

inline constexpr float FULL_STRENGTH = 0.5f;  // at 100: all the light the air scatters was too much in game
inline constexpr UINT LOG_DELAY = 4u;  // fog draws until the copy is read, without waiting for it

// The light on the way to the camera, as large as the game's volume.
struct Scattered {
  ComPtr<ID3D11ShaderResourceView> view;
  ComPtr<ID3D11UnorderedAccessView> target;
  UINT width = 0u;
  UINT height = 0u;
  UINT depth = 0u;
};

struct State {
  reshade::api::device* device = nullptr;  // the first D3D11 device (as ao_full)
  reshade::api::pipeline integrate = {0u};
  ComPtr<ID3D11VertexShader> vertex_shader;
  ComPtr<ID3D11PixelShader> pixel_shader;
  ComPtr<ID3D11SamplerState> linear_clamp;
  ComPtr<ID3D11BlendState> keep_alpha;
  ComPtr<ID3D11Buffer> constants;
  ComPtr<ID3D11ShaderResourceView> constants_view;
  ComPtr<ID3D11Buffer> readback;

  Scattered scattered;
  fog::SceneCopy scene;

  // Of the scene being drawn, up to its fog.
  ComPtr<ID3D11ShaderResourceView> volume;
  bool has_light = false;

  UINT log_age = 0u;    // fog draws since the copy for the log, 0: none yet
  bool logged = false;  // since Debug View was turned on
};

inline State state;
inline ShaderInjectData* injection = nullptr;
inline float setting_strength = 0.f;  // percent
inline float debug_view = 0.f;        // 1: only the light

inline bool Enabled(reshade::api::command_list* cmd_list) {
  return setting_strength > 0.f && cmd_list->get_device() == state.device && state.integrate.handle != 0u
         && state.vertex_shader != nullptr && state.pixel_shader != nullptr && state.linear_clamp != nullptr
         && state.keep_alpha != nullptr && state.constants_view != nullptr && state.readback != nullptr
         && ao_full::state.constants_layout.handle != 0u;
}

// Sun light draws with shadows. The last one counts: the character window's preview has its own.
inline void OnSunLightDraw(reshade::api::command_list* cmd_list) {
  if (!Enabled(cmd_list)) return;
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  auto* constants = state.constants.Get();
  state.has_light =
      // g_CommonParameter.m_Misc2, g_CameraParameter.m_InverseViewMatrix, g_LightParam.m_Direction and m_DiffuseColor
      CopyConstants(context, 0u, 3u * REGISTER_BYTES, REGISTER_BYTES, constants, SCENE_SCALE * REGISTER_BYTES)
      && CopyConstants(context, 1u, 3u * REGISTER_BYTES, 3u * REGISTER_BYTES, constants, INVERSE_VIEW * REGISTER_BYTES)
      && CopyConstants(context, 2u, REGISTER_BYTES, 2u * REGISTER_BYTES, constants, LIGHT * REGISTER_BYTES);
}

// The game's volume pass. Its input, last frame's volume, holds this frame's one behind the blur.
inline bool OnVolumeDraw(reshade::api::command_list* cmd_list) {
  state.volume.Reset();
  if (!Enabled(cmd_list)) return true;
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  if (CopyConstants<ConstantStage::COMPUTE>(context, 0u, 0u, REGISTER_BYTES, state.constants.Get(),
                                            VOLUME * REGISTER_BYTES)) {
    context->CSGetShaderResources(0u, 1u, &state.volume);
  }
  return true;
}

inline bool CreateScattered(ID3D11ShaderResourceView* volume_view) {
  ComPtr<ID3D11Resource> resource;
  volume_view->GetResource(&resource);
  ComPtr<ID3D11Texture3D> volume;
  if (FAILED(resource.As(&volume))) return false;
  D3D11_TEXTURE3D_DESC desc;
  volume->GetDesc(&desc);
  if (state.scattered.target != nullptr && state.scattered.width == desc.Width
      && state.scattered.height == desc.Height && state.scattered.depth == desc.Depth) return true;
  state.scattered = {.width = desc.Width, .height = desc.Height, .depth = desc.Depth};
  desc = {
      .Width = desc.Width,
      .Height = desc.Height,
      .Depth = desc.Depth,
      .MipLevels = 1u,
      .Format = DXGI_FORMAT_R16_FLOAT,
      .Usage = D3D11_USAGE_DEFAULT,
      .BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS,
  };
  auto* device = reinterpret_cast<ID3D11Device*>(state.device->get_native());
  ComPtr<ID3D11Texture3D> texture;
  return SUCCEEDED(device->CreateTexture3D(&desc, nullptr, &texture))
         && SUCCEEDED(device->CreateShaderResourceView(texture.Get(), nullptr, &state.scattered.view))
         && SUCCEEDED(device->CreateUnorderedAccessView(texture.Get(), nullptr, &state.scattered.target));
}

// Once whenever Debug View is turned on: what the traces don't tell, the volume's reach, the light and the fog.
inline void LogConstants(ID3D11DeviceContext* context) {
  if (debug_view == 0.f || state.logged) return;
  if (state.log_age == 0u) {
    auto* constants = state.constants.Get();
    if (!CopyConstants(context, 1u, 0u, 6u * REGISTER_BYTES, constants, FOG * REGISTER_BYTES)
        || !CopyConstants(context, 2u, 0u, 3u * REGISTER_BYTES, constants, HEIGHT_FOG * REGISTER_BYTES)) return;
    context->CopyResource(state.readback.Get(), constants);
  }
  if (++state.log_age < LOG_DELAY) return;
  D3D11_MAPPED_SUBRESOURCE mapped = {};
  if (FAILED(context->Map(state.readback.Get(), 0u, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped))) return;
  std::array<std::array<float, 4>, CONSTANT_COUNT> values;
  std::memcpy(values.data(), mapped.pData, sizeof(values));
  context->Unmap(state.readback.Get(), 0u);
  state.logged = true;
  reshade::log::message(reshade::log::level::info,
                        std::format("ffxiv: light shafts: reach {:.1f} m, scene scale {}",
                                    1.f / values[VOLUME][3], values[SCENE_SCALE][0]).c_str());
  for (UINT i = LIGHT; i < CONSTANT_COUNT; ++i) {
    reshade::log::message(reshade::log::level::info,
                          std::format("ffxiv: light shafts: constant {}: {} {} {} {}", i, values[i][0], values[i][1],
                                      values[i][2], values[i][3]).c_str());
  }
}

// Behind the fog draw, with its constants, depth and render target still bound.
inline void OnFogDrawn(reshade::api::command_list* cmd_list) {
  if (cmd_list->get_device() != state.device) return;
  const auto volume = std::exchange(state.volume, nullptr);
  const bool has_light = std::exchange(state.has_light, false);
  const bool enabled = Enabled(cmd_list);
  if (!enabled || debug_view == 0.f) {
    state.log_age = 0u;
    state.logged = false;
  }
  if (!enabled) {
    state.scene = {};
    state.scattered = {};
    return;
  }
  if (volume == nullptr || !has_light || !CreateScattered(volume.Get())) return;
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  const performance::Scope scope(cmd_list, performance::LIGHT_SHAFTS);
  LogConstants(context);
  // Without the scene the light is drawn over black.
  if (debug_view == 0.f && !fog::CopyScene(context, &state.scene)) return;

  {
    const ComputeBackup compute_backup(cmd_list);
    BindPixelConstants(cmd_list, 1u, 2u);
    BindPixelConstants(cmd_list, 3u, 1u);
    // The target first: D3D11 drops a view of a resource that is still bound as one.
    context->CSSetUnorderedAccessViews(0u, 1u, state.scattered.target.GetAddressOf(), nullptr);
    const std::array<ID3D11ShaderResourceView*, 2> views = {volume.Get(), state.constants_view.Get()};
    context->CSSetShaderResources(0u, static_cast<UINT>(views.size()), views.data());
    injection->custom_pass_0 = setting_strength * FULL_STRENGTH * 0.01f;
    ao_full::Dispatch(cmd_list, state.integrate, state.scattered.width, state.scattered.height);
    injection->custom_pass_0 = 0.f;
  }

  const D3D11StateBackup state_backup(context);
  context->IASetInputLayout(nullptr);
  context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  context->VSSetShader(state.vertex_shader.Get(), nullptr, 0u);
  context->HSSetShader(nullptr, nullptr, 0u);
  context->DSSetShader(nullptr, nullptr, 0u);
  context->GSSetShader(nullptr, nullptr, 0u);
  context->RSSetState(nullptr);
  context->OMSetDepthStencilState(nullptr, 0u);
  context->OMSetBlendState(state.keep_alpha.Get(), nullptr, 0xFFFFFFFFu);
  context->PSSetShader(state.pixel_shader.Get(), nullptr, 0u);
  const std::array<ID3D11ShaderResourceView*, 3> views = {
      (debug_view == 0.f ? state.scene.view.Get() : nullptr), state.scattered.view.Get(), state.constants_view.Get()};
  context->PSSetShaderResources(4u, static_cast<UINT>(views.size()), views.data());
  context->PSSetSamplers(4u, 1u, state.linear_clamp.GetAddressOf());
  context->Draw(3u, 0u);
}

inline void OnInitDevice(reshade::api::device* device) {
  if (device->get_api() != reshade::api::device_api::d3d11 || state.device != nullptr) return;
  state.device = device;
  state.integrate = ao_full::CreateComputePipeline(device, __light_shafts_integrate);

  auto* native = reinterpret_cast<ID3D11Device*>(device->get_native());
  native->CreateVertexShader(__final_vertex_shader.data(), __final_vertex_shader.size(), nullptr, &state.vertex_shader);
  native->CreatePixelShader(__light_shafts.data(), __light_shafts.size(), nullptr, &state.pixel_shader);
  const D3D11_SAMPLER_DESC sampler_desc = {
      .Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR,
      .AddressU = D3D11_TEXTURE_ADDRESS_CLAMP,
      .AddressV = D3D11_TEXTURE_ADDRESS_CLAMP,
      .AddressW = D3D11_TEXTURE_ADDRESS_CLAMP,
      .ComparisonFunc = D3D11_COMPARISON_NEVER,
      .MaxLOD = D3D11_FLOAT32_MAX,
  };
  native->CreateSamplerState(&sampler_desc, &state.linear_clamp);
  D3D11_BLEND_DESC blend_desc = {};
  blend_desc.RenderTarget[0].RenderTargetWriteMask =
      D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;
  native->CreateBlendState(&blend_desc, &state.keep_alpha);
  D3D11_BUFFER_DESC constants_desc = {
      .ByteWidth = CONSTANT_COUNT * REGISTER_BYTES,
      .Usage = D3D11_USAGE_DEFAULT,
      .BindFlags = D3D11_BIND_SHADER_RESOURCE,
      .MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED,
      .StructureByteStride = REGISTER_BYTES,
  };
  native->CreateBuffer(&constants_desc, nullptr, &state.constants);
  if (state.constants != nullptr) {
    native->CreateShaderResourceView(state.constants.Get(), nullptr, &state.constants_view);
  }
  constants_desc.Usage = D3D11_USAGE_STAGING;
  constants_desc.BindFlags = 0u;
  constants_desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  native->CreateBuffer(&constants_desc, nullptr, &state.readback);
}

inline void OnDestroyDevice(reshade::api::device* device) {
  if (device != state.device) return;
  if (state.integrate.handle != 0u) {
    device->destroy_pipeline(state.integrate);
  }
  state = {};
}

// A scene without a fog draw (under water, loading screens) leaves nothing for the next one.
inline void OnPresent(reshade::api::command_queue*, reshade::api::swapchain* swapchain, const reshade::api::rect*,
                      const reshade::api::rect*, uint32_t, const reshade::api::rect*) {
  if (swapchain != puddles::state.swapchain) return;  // another window's, may come in the middle of the scene
  state.volume.Reset();
  state.has_light = false;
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

}  // namespace light_shafts
