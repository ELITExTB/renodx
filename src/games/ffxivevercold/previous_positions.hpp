/*
 * Last frame's view positions, for the reprojection checks of the screen space GI (gi_prepass) and
 * reflections (ssr_trace, ssr_resolve, ssr_temporal): a point reprojected into last frame only
 * takes last frame's color or history if last frame's view position there is the same surface
 * (GiReprojectionError); else, in motion, it reads what was next to or behind it (a thin dark
 * branch took the bright wall behind it, a character's edge the wall's light).
 *
 * Copied once per frame at the background composite where the GI or the reflections ran, behind
 * their passes (its bound view positions, PS t10), so during the passes the copy still holds last
 * frame's. Valid only if it was copied last frame (else another place or time).
 */

#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <cstdint>

#include <include/reshade.hpp>

#include "./composite.hpp"
#include "./shared.h"

namespace previous_positions {

using Microsoft::WRL::ComPtr;

struct State {
  ComPtr<ID3D11Texture2D> texture;
  ComPtr<ID3D11ShaderResourceView> srv;
  bool copied = false;  // copied this frame
  bool valid = false;   // holds last frame's positions
};

inline State state;
inline ShaderInjectData* injection = nullptr;

// Last frame's view positions if they have the given size, else null.
inline ID3D11ShaderResourceView* ViewFor(uint32_t width, uint32_t height) {
  if (!state.valid) return nullptr;
  D3D11_TEXTURE2D_DESC desc;
  state.texture->GetDesc(&desc);
  if (desc.Width != width || desc.Height != height) return nullptr;
  return state.srv.Get();
}

// Behind the GI's and the reflections' passes at a background composite: its view positions (PS
// t9 in Evercold, mip 0), once per frame.
inline void Copy(ID3D11DeviceContext* context) {
  if (state.copied) return;
  ComPtr<ID3D11ShaderResourceView> source_srv;
  context->PSGetShaderResources(composite::VIEW_POSITION_SLOT, 1u, &source_srv);
  ComPtr<ID3D11Resource> resource;
  if (source_srv != nullptr) source_srv->GetResource(&resource);
  ComPtr<ID3D11Texture2D> source;
  if (resource == nullptr || FAILED(resource.As(&source))) return;
  D3D11_TEXTURE2D_DESC desc;
  source->GetDesc(&desc);
  D3D11_TEXTURE2D_DESC copy_desc = {};
  if (state.texture != nullptr) state.texture->GetDesc(&copy_desc);
  if (state.texture == nullptr || copy_desc.Width != desc.Width || copy_desc.Height != desc.Height
      || copy_desc.Format != desc.Format) {
    state.texture.Reset();
    state.srv.Reset();
    state.valid = false;
    if (desc.SampleDesc.Count != 1u) return;
    desc.MipLevels = 1u;
    desc.ArraySize = 1u;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    desc.CPUAccessFlags = 0u;
    desc.MiscFlags = 0u;
    D3D11_SHADER_RESOURCE_VIEW_DESC srv_desc;
    source_srv->GetDesc(&srv_desc);
    srv_desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srv_desc.Texture2D.MostDetailedMip = 0u;
    srv_desc.Texture2D.MipLevels = 1u;
    ComPtr<ID3D11Device> native;
    context->GetDevice(&native);
    if (FAILED(native->CreateTexture2D(&desc, nullptr, &state.texture))
        || FAILED(native->CreateShaderResourceView(state.texture.Get(), &srv_desc, &state.srv))) {
      state.texture.Reset();
      state.srv.Reset();
      return;
    }
  }
  context->CopySubresourceRegion(state.texture.Get(), 0u, 0u, 0u, 0u, source.Get(), 0u, nullptr);
  state.copied = true;
}

inline void OnPresent(reshade::api::command_queue*, reshade::api::swapchain*, const reshade::api::rect*,
                      const reshade::api::rect*, uint32_t, const reshade::api::rect*) {
  state.valid = state.copied;
  state.copied = false;
  // Neither the GI nor the reflections on: free the copy (a full res position target).
  if (injection == nullptr || (injection->custom_gi == 0.f && injection->custom_ssr == 0.f)) state = {};
}

inline void OnDestroyDevice(reshade::api::device*) {
  state = {};
}

inline void Use(DWORD fdw_reason, ShaderInjectData* data) {
  switch (fdw_reason) {
    case DLL_PROCESS_ATTACH:
      injection = data;
      reshade::register_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      reshade::register_event<reshade::addon_event::present>(OnPresent);
      break;
    case DLL_PROCESS_DETACH:
      reshade::unregister_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      reshade::unregister_event<reshade::addon_event::present>(OnPresent);
      break;
  }
}

}  // namespace previous_positions
