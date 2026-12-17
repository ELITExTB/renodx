/*
 * The previous frame's scene color, the light source of the screen space GI (gi.hpp) and the
 * reflected image of the screen space reflections (ssr.hpp).
 *
 * Copied right before the bloom is added to the scene (draw 0x749A1AA3, its render target): the
 * whole scene with characters, fog and effects, still encoded as the background composite writes
 * it (sqrt(color) * m_Misc2.x). The users read it during the next frame's background composite,
 * reprojected with the camera's previous matrices.
 *
 * The copy has kMips mip levels (GenerateMips after the copy, while the reflections are
 * on): a rough reflection ray reads the level that matches the cone it stands for (ssr_trace), so
 * neighboring rays see similar values instead of single bright pixels. Formats without mip
 * generation get a single level.
 *
 * The character window's preview scene (576x960) draws the same composites and bloom with its own
 * targets: the scene is only copied from targets of the size of last frame's largest composite, and
 * only behind a frame in which a user ran (or after two frames without one: start, resize), so the
 * preview's draws don't replace the main scene's copy.
 */

#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstdint>

#include <include/reshade.hpp>

#include "./composite.hpp"
#include "./shared.h"

namespace scene_color {

using Microsoft::WRL::ComPtr;

inline constexpr UINT kMips = 5u;  // levels 0..4

struct State {
  ComPtr<ID3D11Texture2D> texture;
  ComPtr<ID3D11ShaderResourceView> srv;
  bool valid = false;
  bool copied_this_frame = false;  // frames without the bloom draw (loading screens) invalidate it
  bool mips_valid = false;         // mips generated from the current mip 0

  // A user (GI or SSR) ran this frame; frames in a row without one.
  bool used_this_frame = false;
  uint32_t frames_unused = 2u;

  // Largest view position size of a background composite this frame and the last frame.
  uint32_t scene_width = 0u;
  uint32_t scene_height = 0u;
  uint32_t last_scene_width = 0u;
  uint32_t last_scene_height = 0u;
};

inline State state;
inline ShaderInjectData* injection = nullptr;

inline bool Needed() {
  return injection != nullptr && (injection->custom_gi != 0.f || injection->custom_ssr != 0.f);
}

// At every background composite (0x82A522E3): records the size of its view positions (PS t9).
inline void OnBackgroundCompositeDraw(ID3D11DeviceContext* context) {
  if (!Needed()) return;
  ComPtr<ID3D11ShaderResourceView> view;
  context->PSGetShaderResources(composite::VIEW_POSITION_SLOT, 1u, &view);
  ComPtr<ID3D11Resource> resource;
  if (view != nullptr) view->GetResource(&resource);
  ComPtr<ID3D11Texture2D> texture;
  if (resource == nullptr || FAILED(resource.As(&texture))) return;
  D3D11_TEXTURE2D_DESC desc;
  texture->GetDesc(&desc);
  if (static_cast<uint64_t>(desc.Width) * desc.Height > static_cast<uint64_t>(state.scene_width) * state.scene_height) {
    state.scene_width = desc.Width;
    state.scene_height = desc.Height;
  }
}

// The copy if it has the given size (the size of a composite's view positions), else null.
inline ID3D11ShaderResourceView* ViewFor(uint32_t width, uint32_t height) {
  if (!state.valid) return nullptr;
  D3D11_TEXTURE2D_DESC desc;
  state.texture->GetDesc(&desc);
  if (desc.Width != width || desc.Height != height) return nullptr;
  return state.srv.Get();
}

// Mips from the current mip 0, if the copy has them and they are stale: after each copy while the
// reflections are on, and at their first frame after being switched on (the copy was made without
// them, its mips would hold another place or uninitialized memory).
inline void EnsureMips(ID3D11DeviceContext* context) {
  if (!state.valid || state.mips_valid || state.texture == nullptr) return;
  D3D11_TEXTURE2D_DESC desc;
  state.texture->GetDesc(&desc);
  if (desc.MipLevels > 1u) context->GenerateMips(state.srv.Get());
  state.mips_valid = true;
}

// Draw 0x749A1AA3 adds the bloom to the scene color (its render target): copies the scene before.
inline bool OnBloomCompositeDraw(reshade::api::command_list* cmd_list) {
  if (!Needed()) return true;
  if (!state.used_this_frame && state.frames_unused < 2u) return true;
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  ComPtr<ID3D11RenderTargetView> rtv;
  context->OMGetRenderTargets(1u, &rtv, nullptr);
  if (rtv == nullptr) return true;
  ComPtr<ID3D11Resource> resource;
  rtv->GetResource(&resource);
  ComPtr<ID3D11Texture2D> scene;
  if (FAILED(resource.As(&scene))) return true;

  D3D11_TEXTURE2D_DESC desc;
  scene->GetDesc(&desc);
  // Copied into mip 0: single mip, single slice, no MSAA (the game's scene target).
  if (desc.MipLevels != 1u || desc.ArraySize != 1u || desc.SampleDesc.Count != 1u) return true;
  if (state.last_scene_width != 0u && (desc.Width != state.last_scene_width || desc.Height != state.last_scene_height)) {
    return true;
  }
  D3D11_TEXTURE2D_DESC copy_desc = {};
  if (state.texture != nullptr) state.texture->GetDesc(&copy_desc);
  if (state.texture == nullptr || copy_desc.Width != desc.Width || copy_desc.Height != desc.Height
      || copy_desc.Format != desc.Format) {
    state.texture.Reset();
    state.srv.Reset();
    state.valid = false;
    D3D11_RENDER_TARGET_VIEW_DESC rtv_desc;
    rtv->GetDesc(&rtv_desc);
    ComPtr<ID3D11Device> native;
    context->GetDevice(&native);
    UINT support = 0u;
    // 5 levels need 16 pixels (a minimized window's tiny target fails the creation).
    constexpr UINT kNeeded = D3D11_FORMAT_SUPPORT_MIP_AUTOGEN | D3D11_FORMAT_SUPPORT_RENDER_TARGET;
    const bool mips = std::max(desc.Width, desc.Height) >= (1u << (kMips - 1u))
                      && SUCCEEDED(native->CheckFormatSupport(rtv_desc.Format, &support))
                      && (support & kNeeded) == kNeeded;
    desc.MipLevels = mips ? kMips : 1u;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | (mips ? D3D11_BIND_RENDER_TARGET : 0u);
    desc.CPUAccessFlags = 0u;
    desc.MiscFlags = mips ? D3D11_RESOURCE_MISC_GENERATE_MIPS : 0u;
    D3D11_SHADER_RESOURCE_VIEW_DESC srv_desc = {};
    srv_desc.Format = rtv_desc.Format;
    srv_desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srv_desc.Texture2D.MipLevels = desc.MipLevels;
    if (FAILED(native->CreateTexture2D(&desc, nullptr, &state.texture))
        || FAILED(native->CreateShaderResourceView(state.texture.Get(), &srv_desc, &state.srv))) {
      state.texture.Reset();
      state.srv.Reset();
      return true;
    }
  }
  context->CopySubresourceRegion(state.texture.Get(), 0u, 0u, 0u, 0u, scene.Get(), 0u, nullptr);
  state.valid = true;
  state.copied_this_frame = true;
  state.mips_valid = false;
  if (injection->custom_ssr != 0.f) EnsureMips(context);
  return true;
}

inline void OnPresent(reshade::api::command_queue*, reshade::api::swapchain*, const reshade::api::rect*,
                      const reshade::api::rect*, uint32_t, const reshade::api::rect*) {
  state.last_scene_width = state.scene_width;
  state.last_scene_height = state.scene_height;
  state.scene_width = 0u;
  state.scene_height = 0u;
  state.frames_unused = state.used_this_frame ? 0u : std::min(state.frames_unused + 1u, 2u);
  state.used_this_frame = false;
  // Not copied this frame (loading screen, menu): the copy shows another place or time.
  if (!state.copied_this_frame) state.valid = false;
  state.copied_this_frame = false;
  if (!Needed()) {
    // Off: free the copy (a full res scene target).
    state.valid = false;
    state.texture.Reset();
    state.srv.Reset();
  }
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

}  // namespace scene_color
