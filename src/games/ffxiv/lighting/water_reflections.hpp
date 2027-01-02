/*
 * The game's own water reflections, with the mod's trace and mix (water_reflection_trace.hlsli,
 * WaterReflectionMix_0x8DBE0BBF). Off = vanilla.
 *
 * Waves: the game traces with the water's flat normal. It draws the water into a second G-buffer
 * before (light reaches the water through it), with the waves in the normal. That texture goes to
 * the trace at t20 and is let go at the mix, the end of the chain: not at the present, other windows
 * have their own, also on other threads.
 */

#pragma once

#include <Windows.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <include/reshade.hpp>

#include "../shared.h"

namespace water_reflections {

inline ShaderInjectData* injection = nullptr;

inline float setting_enabled = 1.f;

inline Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> normals;  // null: no water drawn

inline bool OnReplace(reshade::api::command_list*) { return setting_enabled != 0.f; }

inline bool HasWaves() { return setting_enabled != 0.f && injection->custom_water_waves != 0.f; }

inline void OnWaterDrawn(reshade::api::command_list* cmd_list) {
  if (!HasWaves()) return;
  Microsoft::WRL::ComPtr<ID3D11RenderTargetView> target;
  reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native())->OMGetRenderTargets(1u, &target, nullptr);
  if (target == nullptr) return;
  Microsoft::WRL::ComPtr<ID3D11Resource> texture;
  target->GetResource(&texture);
  if (normals != nullptr) {
    Microsoft::WRL::ComPtr<ID3D11Resource> current;
    normals->GetResource(&current);
    if (current == texture) return;
  }
  D3D11_RENDER_TARGET_VIEW_DESC target_desc;
  target->GetDesc(&target_desc);
  const D3D11_SHADER_RESOURCE_VIEW_DESC desc = {
      .Format = target_desc.Format,
      .ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D,
      .Texture2D = {.MostDetailedMip = 0u, .MipLevels = 1u},
  };
  Microsoft::WRL::ComPtr<ID3D11Device> device;
  target->GetDevice(&device);
  device->CreateShaderResourceView(texture.Get(), &desc, normals.ReleaseAndGetAddressOf());
}

// Without water t20 is cleared: the trace takes the flat normal then.
inline bool OnTraceDraw(reshade::api::command_list* cmd_list) {
  if (HasWaves()) {
    reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native())->PSSetShaderResources(20u, 1u, normals.GetAddressOf());
  }
  return true;
}

inline bool OnMixDraw(reshade::api::command_list* cmd_list) {
  if (normals != nullptr) {
    normals.Reset();
    reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native())->PSSetShaderResources(20u, 1u, normals.GetAddressOf());
  }
  return true;
}

// The game's reflections can be off: water without trace and mix.
inline void OnDestroyDevice(reshade::api::device* device) {
  if (normals == nullptr) return;
  Microsoft::WRL::ComPtr<ID3D11Device> normals_device;
  normals->GetDevice(&normals_device);
  if (reinterpret_cast<ID3D11Device*>(device->get_native()) == normals_device.Get()) {
    normals.Reset();
  }
}

inline void Use(DWORD fdw_reason, ShaderInjectData* data) {
  switch (fdw_reason) {
    case DLL_PROCESS_ATTACH:
      injection = data;
      reshade::register_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      break;
    case DLL_PROCESS_DETACH:
      reshade::unregister_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      break;
  }
}

}  // namespace water_reflections
