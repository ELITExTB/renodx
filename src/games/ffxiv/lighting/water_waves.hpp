/*
 * The waves in the water reflections (water_reflection_trace.hlsli): the game traces them with the
 * water's flat normal. It draws the water into a second G-buffer before (light reaches the water
 * through it), with the waves in the normal. That texture is kept from there and goes to the
 * trace at t20.
 */

#pragma once

#include <Windows.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <include/reshade.hpp>

#include "../shared.h"

namespace water_waves {

inline ShaderInjectData* injection = nullptr;

// Only from the frame's first water to its end: null without water, and the game can free the texture.
inline Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> normals;

inline void OnWaterDrawn(reshade::api::command_list* cmd_list) {
  if (normals != nullptr || injection->custom_water_waves == 0.f) return;
  Microsoft::WRL::ComPtr<ID3D11RenderTargetView> target;
  reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native())->OMGetRenderTargets(1u, &target, nullptr);
  if (target == nullptr) return;
  Microsoft::WRL::ComPtr<ID3D11Resource> texture;
  target->GetResource(&texture);
  D3D11_RENDER_TARGET_VIEW_DESC target_desc;
  target->GetDesc(&target_desc);
  const D3D11_SHADER_RESOURCE_VIEW_DESC desc = {
      .Format = target_desc.Format,
      .ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D,
      .Texture2D = {.MostDetailedMip = 0u, .MipLevels = 1u},
  };
  Microsoft::WRL::ComPtr<ID3D11Device> device;
  target->GetDevice(&device);
  device->CreateShaderResourceView(texture.Get(), &desc, &normals);
}

// Without waves t20 is cleared: the trace takes the flat normal then.
inline bool OnTraceDraw(reshade::api::command_list* cmd_list) {
  reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native())->PSSetShaderResources(20u, 1u, normals.GetAddressOf());
  return true;
}

inline void OnPresent(reshade::api::command_queue*, reshade::api::swapchain*, const reshade::api::rect*,
                      const reshade::api::rect*, uint32_t, const reshade::api::rect*) {
  normals.Reset();
}

inline void Use(DWORD fdw_reason, ShaderInjectData* data) {
  switch (fdw_reason) {
    case DLL_PROCESS_ATTACH:
      injection = data;
      reshade::register_event<reshade::addon_event::present>(OnPresent);
      break;
    case DLL_PROCESS_DETACH:
      reshade::unregister_event<reshade::addon_event::present>(OnPresent);
      break;
  }
}

}  // namespace water_waves
