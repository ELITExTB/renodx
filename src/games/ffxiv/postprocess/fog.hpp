/*
 * Fog settings for FFXIV's fullscreen fog (Fog_0x57A9C406, Fog_0xDB1A07BF, fog_common.hlsli).
 *
 * The fog pass blends the fog color over the scene target (after the opaque geometry, before
 * water, glass and VFX, which fog themselves and keep the vanilla fog). Strength only scales its
 * opacity in the shader. Hue Preservation needs the scene behind the fog: the scene target (the
 * pass's render target 0) is copied right before the draw and bound at PS t20, unbound after it.
 * The game's passes are replaced only while a setting differs from vanilla.
 */

#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <include/reshade.hpp>

#include "../shared.h"

namespace fog {

using Microsoft::WRL::ComPtr;

inline constexpr UINT SCENE_SLOT = 20u;

struct State {
  ComPtr<ID3D11Texture2D> scene_copy;
  ComPtr<ID3D11ShaderResourceView> scene_copy_srv;
  bool bound = false;
};

inline State state;
inline ShaderInjectData* injection = nullptr;

inline bool Replaced() {
  return injection != nullptr && (injection->custom_fog_strength != 1.f || injection->custom_fog_hue > 0.f);
}

inline bool OnReplace(reshade::api::command_list*) { return Replaced(); }

// Copies the scene target into scene_copy (recreated when its size or format changes).
inline bool CopyScene(ID3D11DeviceContext* context) {
  ComPtr<ID3D11RenderTargetView> rtv;
  context->OMGetRenderTargets(1u, &rtv, nullptr);
  if (rtv == nullptr) return false;
  ComPtr<ID3D11Resource> resource;
  rtv->GetResource(&resource);
  ComPtr<ID3D11Texture2D> scene;
  if (FAILED(resource.As(&scene))) return false;

  D3D11_TEXTURE2D_DESC desc;
  scene->GetDesc(&desc);
  // CopyResource needs identical layouts: single mip, single slice, no MSAA (the game's scene target).
  if (desc.MipLevels != 1u || desc.ArraySize != 1u || desc.SampleDesc.Count != 1u) return false;

  D3D11_TEXTURE2D_DESC copy_desc = {};
  if (state.scene_copy != nullptr) state.scene_copy->GetDesc(&copy_desc);
  if (state.scene_copy == nullptr || copy_desc.Width != desc.Width || copy_desc.Height != desc.Height
      || copy_desc.Format != desc.Format) {
    state.scene_copy.Reset();
    state.scene_copy_srv.Reset();
    D3D11_RENDER_TARGET_VIEW_DESC rtv_desc;
    rtv->GetDesc(&rtv_desc);
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    desc.CPUAccessFlags = 0u;
    desc.MiscFlags = 0u;
    D3D11_SHADER_RESOURCE_VIEW_DESC srv_desc = {
        .Format = rtv_desc.Format,
        .ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D,
        .Texture2D = {.MostDetailedMip = 0u, .MipLevels = 1u},
    };
    ComPtr<ID3D11Device> native;
    context->GetDevice(&native);
    if (FAILED(native->CreateTexture2D(&desc, nullptr, &state.scene_copy))
        || FAILED(native->CreateShaderResourceView(state.scene_copy.Get(), &srv_desc, &state.scene_copy_srv))) {
      state.scene_copy.Reset();
      state.scene_copy_srv.Reset();
      return false;
    }
  }
  context->CopyResource(state.scene_copy.Get(), scene.Get());
  return true;
}

inline bool OnDraw(reshade::api::command_list* cmd_list) {
  if (!Replaced() || injection->custom_fog_hue <= 0.f) {
    // Hue Preservation off: the copy isn't needed any more.
    state.scene_copy.Reset();
    state.scene_copy_srv.Reset();
    return true;
  }
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  if (!CopyScene(context)) {
    // The shader falls back to the vanilla color with t20 unbound: bind null (an earlier pass may
    // have left something there, e.g. the point lights' G-buffer 1).
    ID3D11ShaderResourceView* none = nullptr;
    context->PSSetShaderResources(SCENE_SLOT, 1u, &none);
    return true;
  }
  ID3D11ShaderResourceView* view = state.scene_copy_srv.Get();
  context->PSSetShaderResources(SCENE_SLOT, 1u, &view);
  state.bound = true;
  return true;
}

// Unbinds the copy: the next frame's copy writes it.
inline void OnDrawn(reshade::api::command_list* cmd_list) {
  if (!state.bound) return;
  state.bound = false;
  ID3D11ShaderResourceView* view = nullptr;
  reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native())->PSSetShaderResources(SCENE_SLOT, 1u, &view);
}

inline void OnDestroyDevice(reshade::api::device*) {
  state = {};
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

}  // namespace fog
