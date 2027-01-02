/*
 * The game's own water reflections, with the mod's trace and mix (water_reflection_trace.hlsli,
 * WaterReflectionMix_0x8DBE0BBF). Off = vanilla.
 *
 * Waves: the game traces with the water's flat normal. It draws the water into a second G-buffer
 * before (light reaches the water through it), with the waves in the normal. That texture goes to
 * the trace at t20 and is let go at the tone map, the end of the scene: not at the present, other
 * windows have their own, also on other threads. Not at the mix either, with the game's reflections
 * off it never runs.
 *
 * Sky: where a ray finds nothing, the game's environment map stays (baked, blurred). The trace puts the real sky
 * there (water_sky.hpp, t21), as far as the sky is open: seen at the edge of the screen, else by the sky
 * visibility of the ground below the water (G-buffer 3 .z, t22). The sampler at s15 stays bound, no pixel shader of
 * the game has one there.
 *
 * Rain: the trace puts the rings of the puddles on the water, not under the roofs of their cover map (t23, t24; only
 * with Rain Puddles or Snow Cover) or where the ground below sees no sky.
 *
 * Late water: some of it (most of Tulliyollal's) the game traces after the mix, at full resolution straight into the
 * scene. The surface is drawn over that and finds nothing in the reflection map, it stays without reflections. These
 * draws go into the map instead, over the mix.
 *
 * Full resolution: water_full_resolution.hpp.
 */

#pragma once

#include <Windows.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <array>

#include <include/reshade.hpp>

#include "../../../utils/state.hpp"
#include "../materials/puddles.hpp"
#include "../shared.h"
#include "../ui/performance.hpp"
#include "./water_full_resolution.hpp"
#include "./water_sky.hpp"

namespace water_reflections {

inline constexpr size_t VIEW_COUNT = 5u;  // from t20 on, in the trace

inline ShaderInjectData* injection = nullptr;

inline float setting_enabled = 1.f;
inline float setting_ripples = 0.5f;

inline Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> normals;  // null: no water drawn
inline Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> ground;   // G-buffer 3 of the opaque scene

struct Target {
  Microsoft::WRL::ComPtr<ID3D11RenderTargetView> color;
  Microsoft::WRL::ComPtr<ID3D11DepthStencilView> depth;
  D3D11_VIEWPORT viewport = {};
};
inline Target reflection_map;  // from the mix to the tone map
inline const void* reflection_map_context = nullptr;
inline Target scene;  // during a late trace, else empty

inline Target GetTarget(ID3D11DeviceContext* context) {
  Target target;
  context->OMGetRenderTargets(1u, &target.color, &target.depth);
  UINT viewport_count = 1u;
  context->RSGetViewports(&viewport_count, &target.viewport);
  return target;
}

inline void SetTarget(ID3D11DeviceContext* context, const Target& target) {
  context->OMSetRenderTargets(1u, target.color.GetAddressOf(), target.depth.Get());
  context->RSSetViewports(1u, &target.viewport);
}

inline bool OnReplace(reshade::api::command_list*) { return setting_enabled != 0.f; }

inline bool HasWaves() { return setting_enabled != 0.f && injection->custom_water_waves != 0.f; }

inline bool HasSky() { return setting_enabled != 0.f && injection->custom_water_sky != 0.f; }

// Without a sky (houses, fog, under water) the water the game leaves out stays out.
inline bool OnReplaceMask(reshade::api::command_list*) { return water_sky::state.has_sky; }

inline void OnWaterDrawn(reshade::api::command_list* cmd_list) {
  if (!HasWaves() && !HasSky()) return;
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

// The water is in its G-buffer before the background composite, the sky is drawn behind that. A scene that never got to
// its tone map may have left its sky.
inline void OnBackgroundCompositeDraw(reshade::api::command_list* cmd_list) {
  water_sky::Drop();
  reflection_map = {};
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  water_full_resolution::BeginScene(context, setting_enabled != 0.f);
  injection->custom_water_ripples = (HasSky() ? setting_ripples * puddles::state.rain : 0.f);
  if (!HasSky() || normals == nullptr) return;
  context->PSGetShaderResources(8u, 1u, ground.ReleaseAndGetAddressOf());
}

inline void OnSkyDrawn(reshade::api::command_list* cmd_list) {
  if (!HasSky() || ground == nullptr) return;
  const performance::Scope scope(cmd_list, performance::WATER_SKY);
  water_sky::DrawSky(cmd_list);
}

// Stars and clouds come between the sky and the water. The clouds' shapes are drawn for the cloud shadows too, before
// the sky and with other shaders.
inline bool OnDrawIndexed(reshade::api::command_list* cmd_list, uint32_t index_count, uint32_t instance_count,
                          uint32_t first_index, int32_t vertex_offset, uint32_t first_instance) {
  if (water_sky::clouds_context != reinterpret_cast<const void*>(cmd_list->get_native())) return false;
  const auto draw_stars = [&](UINT sky_slot) {
    const performance::Scope scope(cmd_list, performance::WATER_SKY);
    water_sky::DrawStars(cmd_list, sky_slot, index_count, instance_count, first_index, vertex_offset, first_instance);
  };
  switch (renodx::utils::state::GetCurrentShaderHash(cmd_list, reshade::api::pipeline_stage::pixel_shader)) {
    case 0xE68709DBu:  // the whole sky with the milky way
      draw_stars(3u);
      break;
    case 0x0B9870BBu:  // single stars
      draw_stars(1u);
      break;
    case 0x7DAFDD73u:  // bright ones with rays
      draw_stars(2u);
      break;
    case 0x1F6933D8u:
    case 0x3142D05Du:  // two textures
    case 0x94CB17DEu:  // near the horizon
    case 0xE58E40CDu: {  // near the horizon, two textures
      const performance::Scope scope(cmd_list, performance::WATER_SKY);
      water_sky::DrawClouds(cmd_list, index_count, first_index, vertex_offset);
      break;
    }
    default:
      break;
  }
  return false;
}

// Without water t20 is cleared: the trace takes the flat normal then. Without a sky t21 is.
inline bool OnTraceDraw(reshade::api::command_list* cmd_list) {
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  const bool is_full_resolution = water_full_resolution::OnTraceDraw(context);
  if (!HasWaves() && !HasSky()) return true;
  std::array<ID3D11ShaderResourceView*, VIEW_COUNT> views = {normals.Get(), water_sky::View(context), ground.Get()};
  if (normals != nullptr && puddles::state.has_covers) {  // else the tone map doesn't let go of them
    views[3] = reinterpret_cast<ID3D11ShaderResourceView*>(puddles::state.cover_height.srv.handle);
    views[4] = reinterpret_cast<ID3D11ShaderResourceView*>(puddles::state.cover_tile.srv.handle);
  }
  context->PSSetShaderResources(20u, static_cast<UINT>(views.size()), views.data());
  context->PSSetSamplers(15u, 1u, water_sky::state.sampler.GetAddressOf());
  if (!is_full_resolution && reflection_map.color != nullptr && reflection_map_context == context) {
    scene = GetTarget(context);
    if (scene.color != nullptr) {
      SetTarget(context, reflection_map);
    }
  }
  return true;
}

inline void OnTraceDrawn(reshade::api::command_list* cmd_list) {
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  if (water_full_resolution::OnDrawn(context) || scene.color == nullptr) return;
  SetTarget(context, scene);
  scene = {};
}

inline void OnMixDrawn(reshade::api::command_list* cmd_list) {
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  if (water_full_resolution::OnDrawn(context) || normals == nullptr) return;
  reflection_map = GetTarget(context);
  reflection_map_context = context;
}

inline void OnToneMapDraw(reshade::api::command_list* cmd_list) {
  if (water_full_resolution::scene.context == reinterpret_cast<const void*>(cmd_list->get_native())) {
    water_full_resolution::EndScene();
  }
  if (normals == nullptr) return;
  normals.Reset();
  ground.Reset();
  reflection_map = {};
  water_sky::Drop();
  constexpr std::array<ID3D11ShaderResourceView*, VIEW_COUNT> NO_VIEWS = {};
  reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native())
      ->PSSetShaderResources(20u, static_cast<UINT>(NO_VIEWS.size()), NO_VIEWS.data());
}

inline void OnDestroyDevice(reshade::api::device* device) {
  if (reinterpret_cast<ID3D11Device*>(device->get_native()) == water_sky::state.device) {
    water_sky::Drop();
    water_sky::state = {};
  }
  if (normals == nullptr) return;
  Microsoft::WRL::ComPtr<ID3D11Device> normals_device;
  normals->GetDevice(&normals_device);
  if (reinterpret_cast<ID3D11Device*>(device->get_native()) == normals_device.Get()) {
    normals.Reset();
    ground.Reset();
    reflection_map = {};
  }
}

inline void Use(DWORD fdw_reason, ShaderInjectData* data) {
  switch (fdw_reason) {
    case DLL_PROCESS_ATTACH:
      injection = data;
      water_full_resolution::Use(fdw_reason);
      reshade::register_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      reshade::register_event<reshade::addon_event::draw_indexed>(OnDrawIndexed);
      break;
    case DLL_PROCESS_DETACH:
      water_full_resolution::Use(fdw_reason);
      reshade::unregister_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      reshade::unregister_event<reshade::addon_event::draw_indexed>(OnDrawIndexed);
      break;
  }
}

}  // namespace water_reflections
