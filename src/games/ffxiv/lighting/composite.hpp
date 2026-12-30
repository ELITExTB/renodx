/*
 * The mod's copy of the background composite (Composite_0x3ED01E99), groundwork for SSR.
 *
 * The composite loops over the ambient probes in its constant buffer b2 (g_AmbientParamArray) with
 * a computed index. Compiled by fxc from HLSL, an integer read of a dynamically indexed cbuffer
 * value (the probe's uint env_space_type) turns every read of the buffer into a compare/select
 * chain over all 772 rows: 12k instructions instead of ~600, half the frame rate, and the uint
 * fields come out as 0 (HANDOVER.md). A structured buffer has no such problem, so before the draw
 * the probe part of b2 (64 probes of 192 bytes after the 64-byte header) is copied into one and
 * bound at PS t20, unbound after it. The header (probe count, sky SH) stays in the cbuffer.
 * The screen space reflections (ssr.hpp: the full res result and its 8x8 tile marks) are bound at
 * t21 / t22 the same way.
 */

#pragma once

#include <d3d11_1.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>

#include <include/reshade.hpp>

namespace composite {

using Microsoft::WRL::ComPtr;

inline constexpr UINT PROBE_SLOT = 20u;  // t21 / t22: SSR + tiles, t23: AO bent normal
inline constexpr UINT AMBIENT_SLOT = 2u;  // g_AmbientParamArray
inline constexpr UINT HEADER_BYTES = 64u;  // probe count, sky SH scale, sky SH
inline constexpr UINT PROBE_BYTES = 192u;  // AmbientProbe, 12 rows
inline constexpr UINT PROBE_COUNT = 64u;

struct State {
  ComPtr<ID3D11Buffer> probes;
  ComPtr<ID3D11ShaderResourceView> probes_srv;
  bool bound = false;
};

inline State state;

// Copies the probes out of the bound b2 (also when the game binds it with an offset, D3D11.1) and
// binds the copy, then the SSR views and optional bent normal view (null: none). Without a copy the
// shader reads zeros (no ambient probes, far too dark).
inline void OnDraw(reshade::api::command_list* cmd_list, bool replaced,
                   const std::array<ID3D11ShaderResourceView*, 2>& ssr_views,
                   ID3D11ShaderResourceView* bent_normal_view) {
  if (!replaced) {
    state = {};
    return;
  }
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());

  // Not bound (the replacement then only draws in an emergency, CompositeReady in addon.cpp) until all succeeded.
  // It must not read what others left at the slots then.
  state.bound = false;
  constexpr std::array<ID3D11ShaderResourceView*, 4> NO_VIEWS = {};
  context->PSSetShaderResources(PROBE_SLOT, static_cast<UINT>(NO_VIEWS.size()), NO_VIEWS.data());
  ComPtr<ID3D11Buffer> ambient;
  UINT first_constant = 0u;
  UINT num_constants = 0u;  // 0: the whole buffer (D3D11.0 binding)
  if (ComPtr<ID3D11DeviceContext1> context1; SUCCEEDED(context->QueryInterface(IID_PPV_ARGS(&context1)))) {
    context1->PSGetConstantBuffers1(AMBIENT_SLOT, 1u, &ambient, &first_constant, &num_constants);
  } else {
    context->PSGetConstantBuffers(AMBIENT_SLOT, 1u, &ambient);
  }
  if (ambient == nullptr) return;
  D3D11_BUFFER_DESC ambient_desc;
  ambient->GetDesc(&ambient_desc);
  // The bound range: the buffer from the offset on, at most the constants the binding covers.
  const UINT bound_end = num_constants != 0u ? std::min((first_constant + num_constants) * 16u, ambient_desc.ByteWidth)
                                             : ambient_desc.ByteWidth;
  const UINT probes_begin = first_constant * 16u + HEADER_BYTES;
  if (probes_begin >= bound_end) return;
  // A smaller buffer holds fewer probes; the shader reads only the first param_num.
  const UINT probes_end = std::min(probes_begin + PROBE_BYTES * PROBE_COUNT, bound_end);

  if (state.probes_srv == nullptr) {
    ComPtr<ID3D11Device> device;
    context->GetDevice(&device);
    const D3D11_BUFFER_DESC desc = {
        .ByteWidth = PROBE_BYTES * PROBE_COUNT,
        .Usage = D3D11_USAGE_DEFAULT,
        .BindFlags = D3D11_BIND_SHADER_RESOURCE,
        .CPUAccessFlags = 0u,
        .MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED,
        .StructureByteStride = PROBE_BYTES,
    };
    D3D11_SHADER_RESOURCE_VIEW_DESC srv_desc = {
        .Format = DXGI_FORMAT_UNKNOWN,
        .ViewDimension = D3D11_SRV_DIMENSION_BUFFER,
    };
    srv_desc.Buffer.FirstElement = 0u;
    srv_desc.Buffer.NumElements = PROBE_COUNT;
    if (FAILED(device->CreateBuffer(&desc, nullptr, &state.probes))
        || FAILED(device->CreateShaderResourceView(state.probes.Get(), &srv_desc, &state.probes_srv))) {
      state = {};
      return;
    }
  }

  const D3D11_BOX box = {.left = probes_begin, .top = 0u, .front = 0u, .right = probes_end, .bottom = 1u, .back = 1u};
  context->CopySubresourceRegion(state.probes.Get(), 0u, 0u, 0u, 0u, ambient.Get(), 0u, &box);
  const std::array<ID3D11ShaderResourceView*, 4> views = {state.probes_srv.Get(), ssr_views[0], ssr_views[1],
                                                          bent_normal_view};
  context->PSSetShaderResources(PROBE_SLOT, static_cast<UINT>(views.size()), views.data());
  state.bound = true;
}

inline void OnDrawn(reshade::api::command_list* cmd_list) {
  if (!state.bound) return;
  state.bound = false;
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  const std::array<ID3D11ShaderResourceView*, 4> views = {};
  context->PSSetShaderResources(PROBE_SLOT, static_cast<UINT>(views.size()), views.data());
}

inline void OnDestroyDevice(reshade::api::device*) {
  state = {};
}

inline void Use(DWORD fdw_reason) {
  switch (fdw_reason) {
    case DLL_PROCESS_ATTACH:
      reshade::register_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      break;
    case DLL_PROCESS_DETACH:
      reshade::unregister_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      break;
  }
}

}  // namespace composite
