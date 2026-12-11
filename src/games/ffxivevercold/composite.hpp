/*
 * The mod's copy of the background composite (Composite_0x82A522E3, Evercold), groundwork for SSR.
 *
 * The composite loops over the ambient probes in its constant buffer b2 (g_AmbientParamArray) with
 * a computed index. Compiled by fxc from HLSL, an integer read of a dynamically indexed cbuffer
 * value (the probe's uint env_space_type) turns every read of the buffer into a compare/select
 * chain over all 772 rows: 12k instructions instead of ~600, half the frame rate, and the uint
 * fields come out as 0 (the FFXIV mod's HANDOVER.md). A structured buffer has no such problem, so
 * before the draw b2 is copied into one as float4 rows (the translation's cb2[row] reads stay as
 * they are; the probes start at row 4, 12 rows each) and bound at PS t20, unbound after it. The
 * header (probe count, sky SH) is read from the cbuffer itself. Its g_ShaderTypeParameter (b3) is
 * bound by shader_types.hpp.
 * The screen space reflections (ssr.hpp) are bound at t21/t22 the same way, with a linear clamp
 * sampler at s10 for their mip pyramid (the composite's own samplers end at s9).
 */

#pragma once

#include <d3d11_1.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>

#include <include/reshade.hpp>

namespace composite {

using Microsoft::WRL::ComPtr;

// The game's composite bindings the mod's passes read (gi.hpp, ssr.hpp, scene_color.hpp); Evercold
// binds every texture one register lower than the game (7.x), g_ShaderTypeParameter is a cbuffer there.
inline constexpr UINT LIGHT_DIFFUSE_SLOT = 2u;
inline constexpr UINT GBUFFER_SLOT = 4u;
inline constexpr UINT GBUFFER1_SLOT = 5u;
inline constexpr UINT GBUFFER4_SLOT = 8u;
inline constexpr UINT VIEW_POSITION_SLOT = 9u;
inline constexpr UINT TEXTURE_COUNT = 10u;
inline constexpr UINT SHADER_TYPE_SLOT = 3u;  // g_ShaderTypeParameter, b3 (shader_types.hpp)

inline constexpr UINT PROBE_SLOT = 20u;  // t21/t22: SSR pyramid and blur level
inline constexpr UINT SSR_SAMPLER_SLOT = 10u;
inline constexpr UINT AMBIENT_SLOT = 2u;  // g_AmbientParamArray
inline constexpr UINT ROW_BYTES = 16u;
inline constexpr UINT ROW_COUNT = 4u + 64u * 12u;  // header, 64 probes of 12 rows

struct State {
  ComPtr<ID3D11Buffer> probes;
  ComPtr<ID3D11ShaderResourceView> probes_srv;
  ComPtr<ID3D11SamplerState> ssr_sampler;
  bool bound = false;
};

inline State state;

// Copies the probes out of the bound b2 (also when the game binds it with an offset, D3D11.1) and
// binds the copy, then the SSR views (null: none). Without a copy the shader reads zeros (no
// ambient probes, far too dark).
inline void OnDraw(reshade::api::command_list* cmd_list, bool replaced, const std::array<ID3D11ShaderResourceView*, 2>& ssr_views) {
  if (!replaced) {
    state = {};
    return;
  }
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());

  ComPtr<ID3D11Buffer> ambient;
  UINT first_constant = 0u;
  if (ComPtr<ID3D11DeviceContext1> context1; SUCCEEDED(context->QueryInterface(IID_PPV_ARGS(&context1)))) {
    UINT num_constants = 0u;
    context1->PSGetConstantBuffers1(AMBIENT_SLOT, 1u, &ambient, &first_constant, &num_constants);
  } else {
    context->PSGetConstantBuffers(AMBIENT_SLOT, 1u, &ambient);
  }
  if (ambient == nullptr) return;
  D3D11_BUFFER_DESC ambient_desc;
  ambient->GetDesc(&ambient_desc);
  const UINT rows_begin = first_constant * ROW_BYTES;
  if (rows_begin >= ambient_desc.ByteWidth) return;
  // A smaller buffer holds fewer probes; the shader reads only the first param_num.
  const UINT rows_end = std::min(rows_begin + ROW_BYTES * ROW_COUNT, ambient_desc.ByteWidth);

  if (state.probes_srv == nullptr) {
    ComPtr<ID3D11Device> device;
    context->GetDevice(&device);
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
    const D3D11_SAMPLER_DESC sampler_desc = {
        .Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR,
        .AddressU = D3D11_TEXTURE_ADDRESS_CLAMP,
        .AddressV = D3D11_TEXTURE_ADDRESS_CLAMP,
        .AddressW = D3D11_TEXTURE_ADDRESS_CLAMP,
        .MipLODBias = 0.f,
        .MaxAnisotropy = 1u,
        .ComparisonFunc = D3D11_COMPARISON_NEVER,
        .BorderColor = {0.f, 0.f, 0.f, 0.f},
        .MinLOD = 0.f,
        .MaxLOD = D3D11_FLOAT32_MAX,
    };
    if (FAILED(device->CreateBuffer(&desc, nullptr, &state.probes))
        || FAILED(device->CreateShaderResourceView(state.probes.Get(), &srv_desc, &state.probes_srv))
        || FAILED(device->CreateSamplerState(&sampler_desc, &state.ssr_sampler))) {
      state = {};
      return;
    }
  }

  const D3D11_BOX box = {.left = rows_begin, .top = 0u, .front = 0u, .right = rows_end, .bottom = 1u, .back = 1u};
  context->CopySubresourceRegion(state.probes.Get(), 0u, 0u, 0u, 0u, ambient.Get(), 0u, &box);
  const std::array<ID3D11ShaderResourceView*, 3> views = {state.probes_srv.Get(), ssr_views[0], ssr_views[1]};
  context->PSSetShaderResources(PROBE_SLOT, static_cast<UINT>(views.size()), views.data());
  ID3D11SamplerState* sampler = state.ssr_sampler.Get();
  context->PSSetSamplers(SSR_SAMPLER_SLOT, 1u, &sampler);
  state.bound = true;
}

inline void OnDrawn(reshade::api::command_list* cmd_list) {
  if (!state.bound) return;
  state.bound = false;
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  const std::array<ID3D11ShaderResourceView*, 3> views = {};
  context->PSSetShaderResources(PROBE_SLOT, static_cast<UINT>(views.size()), views.data());
  ID3D11SamplerState* sampler = nullptr;
  context->PSSetSamplers(SSR_SAMPLER_SLOT, 1u, &sampler);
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
