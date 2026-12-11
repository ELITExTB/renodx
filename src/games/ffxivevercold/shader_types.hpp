/*
 * g_ShaderTypeParameter: the lighting parameters of the material types (256 x 128 bytes: lighting
 * type, subsurface profile, hair and sheen terms), indexed by the material id in the G-buffer.
 *
 * The 7.x game binds it as a structured buffer (t2). Evercold binds it as a constant buffer and reads
 * it with that dynamic index. fxc compiles an integer read of a dynamically indexed constant buffer
 * into a compare/select chain over all rows (2044 here; see the composite in the FFXIV mod's
 * HANDOVER.md), so the mod's translations of these shaders (scripts/asm_to_hlsl.py) read a copy of
 * it instead: StructuredBuffer<float4> rows at PS t30. Bind() copies the constant buffer bound at the
 * shader's register into it before a replaced draw, once per frame and buffer (the table is filled
 * once per frame), and binds the copy.
 */

#pragma once

#include <d3d11_1.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstdint>
#include <span>

#include <include/reshade.hpp>

namespace shader_types {

using Microsoft::WRL::ComPtr;

inline constexpr UINT ROWS_SLOT = 30u;
inline constexpr UINT ROW_BYTES = 16u;
inline constexpr UINT ROW_COUNT = 2048u;
inline constexpr uint32_t NO_SLOT = 255u;

// A generated shader (scripts/generate_point_lights.py, generate_from_asm.py): its constant buffer
// register of g_ShaderTypeParameter, NO_SLOT if it doesn't read it with a dynamic index.
struct GeneratedShader {
  uint32_t crc32;
  std::span<const uint8_t> code;
  uint32_t shader_type_slot;
};

struct State {
  // The device the copy belongs to (another device, e.g. a temporary one of an upscaler, gets its own).
  ID3D11Device* device = nullptr;
  ComPtr<ID3D11Buffer> rows;
  ComPtr<ID3D11ShaderResourceView> rows_srv;
  // The constant buffer (and D3D11.1 offset) copied this frame; compared only, never dereferenced.
  ID3D11Buffer* copied_buffer = nullptr;
  UINT copied_first_constant = 0u;
};

inline State state;

inline void Bind(reshade::api::command_list* cmd_list, uint32_t cb_slot) {
  if (cb_slot == NO_SLOT) return;
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());

  ComPtr<ID3D11Buffer> source;
  UINT first_constant = 0u;
  if (ComPtr<ID3D11DeviceContext1> context1; SUCCEEDED(context->QueryInterface(IID_PPV_ARGS(&context1)))) {
    UINT num_constants = 0u;
    context1->PSGetConstantBuffers1(cb_slot, 1u, &source, &first_constant, &num_constants);
  } else {
    context->PSGetConstantBuffers(cb_slot, 1u, &source);
  }
  if (source == nullptr) return;

  ComPtr<ID3D11Device> device;
  context->GetDevice(&device);
  if (device.Get() != state.device) state = {};
  if (state.rows_srv == nullptr) {
    const D3D11_BUFFER_DESC desc = {
        .ByteWidth = ROW_BYTES * ROW_COUNT,
        .Usage = D3D11_USAGE_DEFAULT,
        .BindFlags = D3D11_BIND_SHADER_RESOURCE,
        .CPUAccessFlags = 0u,
        .MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED,
        .StructureByteStride = ROW_BYTES,
    };
    D3D11_SHADER_RESOURCE_VIEW_DESC srv_desc = {
        .Format = DXGI_FORMAT_UNKNOWN,
        .ViewDimension = D3D11_SRV_DIMENSION_BUFFER,
    };
    srv_desc.Buffer.FirstElement = 0u;
    srv_desc.Buffer.NumElements = ROW_COUNT;
    if (FAILED(device->CreateBuffer(&desc, nullptr, &state.rows))
        || FAILED(device->CreateShaderResourceView(state.rows.Get(), &srv_desc, &state.rows_srv))) {
      state = {};
      return;
    }
    state.device = device.Get();
  }

  if (source.Get() != state.copied_buffer || first_constant != state.copied_first_constant) {
    D3D11_BUFFER_DESC source_desc;
    source->GetDesc(&source_desc);
    const UINT begin = first_constant * ROW_BYTES;
    if (begin >= source_desc.ByteWidth) return;
    const D3D11_BOX box = {
        .left = begin,
        .top = 0u,
        .front = 0u,
        .right = std::min(begin + ROW_BYTES * ROW_COUNT, source_desc.ByteWidth),
        .bottom = 1u,
        .back = 1u,
    };
    context->CopySubresourceRegion(state.rows.Get(), 0u, 0u, 0u, 0u, source.Get(), 0u, &box);
    state.copied_buffer = source.Get();
    state.copied_first_constant = first_constant;
  }
  ID3D11ShaderResourceView* view = state.rows_srv.Get();
  context->PSSetShaderResources(ROWS_SLOT, 1u, &view);
}

inline void OnPresent(reshade::api::command_queue*, reshade::api::swapchain*, const reshade::api::rect*,
                      const reshade::api::rect*, uint32_t, const reshade::api::rect*) {
  state.copied_buffer = nullptr;
}

inline void OnDestroyDevice(reshade::api::device*) {
  state = {};
}

inline void Use(DWORD fdw_reason) {
  switch (fdw_reason) {
    case DLL_PROCESS_ATTACH:
      reshade::register_event<reshade::addon_event::present>(OnPresent);
      reshade::register_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      break;
    case DLL_PROCESS_DETACH:
      reshade::unregister_event<reshade::addon_event::present>(OnPresent);
      reshade::unregister_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      break;
  }
}

}  // namespace shader_types
