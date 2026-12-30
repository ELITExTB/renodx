/*
 * Parallax occlusion mapping of the background materials (external renodx\ffxiv-parallax.pak): a
 * better march than the game's and sun shadows inside the relief, each with its own switch, and the
 * relief's height for rain puddles and snow (puddles.hpp).
 *
 * The materials trace towards the sun (parallax.hlsli) and leave shadow and height in G-buffer 3 .z next to
 * the sky visibility the game keeps there (parallax_shadow.hlsli). Its two readers decode it: the
 * background composite (Composite_0x3ED01E99) and SkyVisibility_0xADE72072, which runs right before
 * the sun light and already binds G-buffer 3; its view is kept for the sun shaders (t25).
 * The materials draw before the sun, so they get its direction from a few frames ago: read back from
 * the sun's constants into world space (it moves slowly, the camera's rotation is taken out).
 * Shadows are only written (custom_parallax_shadow > 0, changed at present) while both readers ran
 * replaced a moment ago, the sun is known and the G-buffer is RGBA16F. The heights
 * (custom_parallax_height) need the composite and the format only: they stay without a sun. Should the
 * mod's composite fail in a frame that already has them, the game's one reads the packed values; they
 * stop with that frame.
 */

#pragma once

#include <Windows.h>

#include <d3d11_1.h>
#include <wrl/client.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>

#include <include/reshade.hpp>

#include "../core/shader_pack.hpp"
#include "../shared.h"
#include "./puddles.hpp"

namespace parallax {

using Microsoft::WRL::ComPtr;

inline constexpr UINT SUN_SHADOW_SLOT = 25u;  // parallax_sun_shadow.hlsli: G-buffer 3, puddles, snow
inline constexpr uint32_t MIN_PACK_VERSION = 2u;  // older ones write G-buffer 3 .z differently
inline constexpr UINT CAMERA_SLOT = 1u;       // of the sun shaders: g_CameraParameter, m_InverseViewMatrix
inline constexpr UINT CAMERA_OFFSET = 48u;
inline constexpr UINT CAMERA_BYTES = 48u;
inline constexpr UINT LIGHT_SLOT = 2u;  // g_LightParam, m_Direction (view space, towards the sun)
inline constexpr UINT LIGHT_OFFSET = 16u;
inline constexpr UINT LIGHT_BYTES = 12u;
inline constexpr UINT READBACK_BYTES = 64u;
inline constexpr uint32_t READBACK_FRAMES = 4u;
// Presents without a sun or composite draw before the shadows stop: more than one, Dalamud's windows
// present on the game's device too.
inline constexpr uint32_t MAX_IDLE_PRESENTS = 8u;

struct State {
  reshade::api::device* device = nullptr;  // first D3D11 device, see ao_full::State
  ComPtr<ID3D11ShaderResourceView> gbuffer3;  // of the scene being lit, from SkyVisibility to the present
  std::array<ComPtr<ID3D11Buffer>, READBACK_FRAMES> readback;
  uint32_t copies = 0u;
  uint32_t read_copies = 0u;
  bool copied_this_frame = false;
  bool sun_bound = false;
  bool scene_open = false;  // materials wrote shadows or heights, the composite hasn't drawn yet
  uint32_t scene_presents = 0u;  // while it is open
  bool composite_failed = false;
  bool logged_composite_failure = false;
  uint32_t idle_sun = MAX_IDLE_PRESENTS;
  uint32_t idle_composite = MAX_IDLE_PRESENTS;
  uint32_t idle_gbuffer3 = MAX_IDLE_PRESENTS;
  std::array<float, 3> sun = {};  // world direction towards the sun, 0: not known
  DXGI_FORMAT logged_format = DXGI_FORMAT_UNKNOWN;
};

inline State state;
inline shader_pack::Pack pack;
inline ShaderInjectData* injection = nullptr;
inline float setting_shadows = 0.f;
inline float setting_shadow_strength = 100.f;  // percent
inline float setting_follow_relief = 0.7f;

inline const std::string& StatusText() {
  return pack.StatusText();
}

inline void Unload(std::string status_text = "not installed (vanilla parallax)") {
  shader_pack::Unload(&pack, std::move(status_text));
}

inline void Load(HMODULE addon_module) {
  shader_pack::Load(&pack, addon_module, L"ffxiv-parallax.pak", "ffxiv-parallax.pak",
                    shader_pack::kTypeParallax, 0u, "vanilla parallax", MIN_PACK_VERSION);
}

inline bool ShadowsWanted() {
  return pack.Loaded() && setting_shadows != 0.f && setting_shadow_strength > 0.f;
}

// Heights for the rain puddles and the snow cover.
inline bool HeightsWanted() {
  return pack.Loaded() && setting_follow_relief > 0.f && puddles::Enabled();
}

// Whether the materials write shadows or heights into G-buffer 3 .z.
inline bool Encoding() {
  return injection->custom_parallax_shadow > 0.f || injection->custom_parallax_height > 0.f;
}

// Whether G-buffer 3 .z may hold them, so its readers have to decode it.
inline bool DecodeNeeded() {
  return ShadowsWanted() || HeightsWanted() || Encoding();
}

inline bool OnMaterialReplace(reshade::api::command_list* cmd_list) {
  if (!Encoding()) return injection->custom_parallax != 0.f;
  // Not behind this frame's composite (idle 0 until the present): nothing would close the scene again.
  if (state.idle_composite != 0u && cmd_list->get_device() == state.device) {
    state.scene_open = true;
  }
  return true;
}

inline bool OnSkyVisibilityReplace(reshade::api::command_list*) {
  return DecodeNeeded();
}

// SkyVisibility_0xADE72072, before the sun light: G-buffer 3 at t0.
inline bool OnSkyVisibilityDraw(reshade::api::command_list* cmd_list) {
  if (cmd_list->get_device() != state.device) return true;
  state.gbuffer3.Reset();
  if (!DecodeNeeded()) return true;
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  ComPtr<ID3D11ShaderResourceView> view;
  context->PSGetShaderResources(0u, 1u, &view);
  if (view == nullptr) return true;
  D3D11_SHADER_RESOURCE_VIEW_DESC desc;
  view->GetDesc(&desc);
  if (desc.Format != state.logged_format) {
    state.logged_format = desc.Format;
    const std::string message = "ffxiv: parallax shadows: G-buffer 3 has format " + std::to_string(desc.Format)
                                + (desc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT
                                       ? ""
                                       : " (not supported, shadows and heights stay off)");
    reshade::log::message(reshade::log::level::info, message.c_str());
  }
  if (desc.Format != DXGI_FORMAT_R16G16B16A16_FLOAT) return true;
  state.gbuffer3 = std::move(view);
  state.idle_gbuffer3 = 0u;
  return true;
}

// Copies a part of a bound constant buffer (also with an offset, D3D11.1); false: not bound.
inline bool CopyConstants(ID3D11DeviceContext* context, UINT slot, UINT offset, UINT size,
                          ID3D11Buffer* target, UINT target_offset) {
  ComPtr<ID3D11Buffer> source;
  UINT first_constant = 0u;
  UINT num_constants = 0u;
  if (ComPtr<ID3D11DeviceContext1> context1; SUCCEEDED(context->QueryInterface(IID_PPV_ARGS(&context1)))) {
    context1->PSGetConstantBuffers1(slot, 1u, &source, &first_constant, &num_constants);
  } else {
    context->PSGetConstantBuffers(slot, 1u, &source);
  }
  if (source == nullptr) return false;
  D3D11_BUFFER_DESC desc;
  source->GetDesc(&desc);
  const UINT begin = first_constant * 16u + offset;
  if (begin + size > desc.ByteWidth) return false;
  const D3D11_BOX box = {.left = begin, .top = 0u, .front = 0u, .right = begin + size, .bottom = 1u, .back = 1u};
  context->CopySubresourceRegion(target, 0u, target_offset, 0u, 0u, source.Get(), 0u, &box);
  return true;
}

// Sun light draws of the opaque scene: binds G-buffer 3 with what covers the relief and copies the first one's
// direction.
inline void OnSunLightDraw(reshade::api::command_list* cmd_list) {
  if (!DecodeNeeded() || cmd_list->get_device() != state.device) return;
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  // Also without a G-buffer: whatever the game left at the slot must not be read.
  const auto covers = puddles::CoverViews();
  const std::array<ID3D11ShaderResourceView*, 3> views = {state.gbuffer3.Get(), covers[0], covers[1]};
  context->PSSetShaderResources(SUN_SHADOW_SLOT, static_cast<UINT>(views.size()), views.data());
  state.sun_bound = true;
  if (state.gbuffer3 == nullptr || state.copied_this_frame) return;

  auto& readback = state.readback[state.copies % READBACK_FRAMES];
  if (readback == nullptr) {
    ComPtr<ID3D11Device> device;
    context->GetDevice(&device);
    const D3D11_BUFFER_DESC desc = {
        .ByteWidth = READBACK_BYTES,
        .Usage = D3D11_USAGE_STAGING,
        .CPUAccessFlags = D3D11_CPU_ACCESS_READ,
    };
    if (FAILED(device->CreateBuffer(&desc, nullptr, &readback))) return;
  }
  if (!CopyConstants(context, CAMERA_SLOT, CAMERA_OFFSET, CAMERA_BYTES, readback.Get(), 0u)
      || !CopyConstants(context, LIGHT_SLOT, LIGHT_OFFSET, LIGHT_BYTES, readback.Get(), CAMERA_BYTES)) return;
  ++state.copies;
  state.copied_this_frame = true;
  state.idle_sun = 0u;
}

inline void OnSunLightDrawn(reshade::api::command_list* cmd_list) {
  if (!state.sun_bound) return;
  state.sun_bound = false;
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  constexpr std::array<ID3D11ShaderResourceView*, 3> NO_VIEWS = {};
  context->PSSetShaderResources(SUN_SHADOW_SLOT, static_cast<UINT>(NO_VIEWS.size()), NO_VIEWS.data());
}

// The composite draws: the mod's (it decodes the sky visibility) or, should that fail, the game's.
inline void OnCompositeDraw(reshade::api::command_list* cmd_list, bool is_replaced) {
  if (cmd_list->get_device() != state.device) return;
  state.scene_open = false;
  state.scene_presents = 0u;
  if (is_replaced) {
    state.idle_composite = 0u;
    return;
  }
  if (!Encoding()) return;
  state.composite_failed = true;
  if (state.logged_composite_failure) return;
  state.logged_composite_failure = true;
  reshade::log::message(reshade::log::level::warning,
                        "ffxiv: parallax shadows: the mod's composite couldn't draw, "
                        "shadows and heights stop (logged once)");
}

// Everything but the device, the buffers and what was logged: the sun has to be read anew.
inline void ResetTracking() {
  state = {
      .device = state.device,
      .readback = std::move(state.readback),
      .logged_composite_failure = state.logged_composite_failure,
      .logged_format = state.logged_format,
  };
  injection->custom_parallax_shadow = 0.f;
  injection->custom_parallax_height = 0.f;
  injection->custom_parallax_sun_x = 0.f;
  injection->custom_parallax_sun_y = 0.f;
  injection->custom_parallax_sun_z = 0.f;
}

// The oldest copy of the ring, READBACK_FRAMES - 1 frames old; not waited for.
inline void ReadSun(ID3D11DeviceContext* context) {
  if (state.copies < READBACK_FRAMES || state.copies == state.read_copies) return;
  auto* readback = state.readback[state.copies % READBACK_FRAMES].Get();
  D3D11_MAPPED_SUBRESOURCE mapped = {};
  if (FAILED(context->Map(readback, 0u, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped))) return;
  std::array<float, READBACK_BYTES / sizeof(float)> values;
  std::memcpy(values.data(), mapped.pData, READBACK_BYTES);
  context->Unmap(readback, 0u);
  state.read_copies = state.copies;

  // Rows of the inverse view matrix (3x4) times the direction behind them.
  std::array<float, 3> sun = {};
  for (size_t row = 0u; row < sun.size(); ++row) {
    for (size_t column = 0u; column < sun.size(); ++column) {
      sun[row] += values[row * 4u + column] * values[CAMERA_BYTES / sizeof(float) + column];
    }
  }
  const float length = std::hypot(sun[0], sun[1], sun[2]);
  if (!std::isfinite(length) || length < 0.5f || length > 2.f) {
    state.sun = {};
    return;
  }
  state.sun = {sun[0] / length, sun[1] / length, sun[2] / length};
}

inline void OnPresent(reshade::api::command_queue* queue, reshade::api::swapchain*, const reshade::api::rect*,
                      const reshade::api::rect*, uint32_t, const reshade::api::rect*) {
  if (injection == nullptr || state.device == nullptr || queue->get_device() != state.device) return;
  // Between the materials and the composite: another window's present, nothing may change now.
  // Limited, the composite can be missing (loading): the scene is given up then.
  if (state.scene_open && ++state.scene_presents < MAX_IDLE_PRESENTS) return;
  if (state.scene_open || (!ShadowsWanted() && !HeightsWanted())) {
    ResetTracking();
    return;
  }
  state.gbuffer3.Reset();
  state.copied_this_frame = false;
  if (state.composite_failed) {
    state.composite_failed = false;
    state.idle_composite = MAX_IDLE_PRESENTS;
  }

  auto has_run = [](uint32_t* idle_presents) {
    if (*idle_presents >= MAX_IDLE_PRESENTS) return false;
    ++*idle_presents;
    return true;
  };
  const bool has_composite = has_run(&state.idle_composite);
  const bool has_gbuffer3 = has_run(&state.idle_gbuffer3);
  if (has_run(&state.idle_sun)) {
    ReadSun(reinterpret_cast<ID3D11DeviceContext*>(queue->get_immediate_command_list()->get_native()));
  } else {  // no sun (interiors, loading): the ring is stale once there is one again
    state.copies = 0u;
    state.read_copies = 0u;
    state.sun = {};
  }

  const bool has_sun = state.sun != std::array<float, 3>{};
  injection->custom_parallax_shadow = ((ShadowsWanted() && has_composite && has_gbuffer3 && has_sun)
                                           ? setting_shadow_strength / 100.f
                                           : 0.f);
  injection->custom_parallax_height = ((HeightsWanted() && has_composite
                                        && state.logged_format == DXGI_FORMAT_R16G16B16A16_FLOAT)
                                           ? setting_follow_relief
                                           : 0.f);
  injection->custom_parallax_sun_x = state.sun[0];
  injection->custom_parallax_sun_y = state.sun[1];
  injection->custom_parallax_sun_z = state.sun[2];
}

inline void OnInitDevice(reshade::api::device* device) {
  if (device->get_api() != reshade::api::device_api::d3d11 || state.device != nullptr) return;
  state.device = device;
}

inline void OnDestroyDevice(reshade::api::device* device) {
  if (device != state.device) return;
  ResetTracking();
  state = {};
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

}  // namespace parallax
