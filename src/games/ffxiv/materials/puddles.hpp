/*
 * Rain puddles: a pass over the finished G-buffer, before anything reads it (AO, lights, reflections),
 * so it covers every ground without touching the 5232 background materials.
 *
 * Behind the game's velocity pass 0x4C699FFE, the first pass after the G-buffer:
 *   - puddles_cover (compute) keeps the roof heights in a map fixed in the world, from the top down
 *     height map of the sky occlusion (last frame's, with its camera; without Sky Occlusion only the
 *     game's baked sky visibility keeps covered ground dry),
 *   - puddles_ground, puddles_measure and puddles_flatness (compute) keep the height of the ground on
 *     screen and how level it is in two more of them: measured around each pixel, the puddles moved with
 *     the view and showed the outlines of characters,
 *   - puddles_mask (compute) finds the puddles from the game's wetness (G-buffer 1 .w), and the ground
 *     under roofs from these maps,
 *   - puddles_apply blends them into G-buffer 0, 1, 2 and 4 in one draw.
 * Behind the game's depth copy 0xC47369C6 that follows the water, puddles_water (compute) keeps the height
 * of the water in another map: no puddles on the ground below it.
 * The game's rain, splashes and snow (materials/rain/, materials/snow/) read the maps of roofs and ground;
 * while it rains, puddles_mask puts the rings of the drops into the puddles.
 * Snow cover, a setting of its own with the same maps: snow_mask (compute) and snow_apply (one draw) behind the
 * puddles. The game only draws flakes: while it does, the cover grows, then it melts. Falling leaves
 * and other weather have shaders of their own, with the sun's shadows (generate_from_asm.py, IsSnow).
 * The G-buffer is the one last frame's background composite read (PS t5-t9): there the views are the
 * ones really bound, also with the swap chain mod's cloned targets (HDR10).
 */

#pragma once

#include <Windows.h>

#include <d3d11_1.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <initializer_list>
#include <utility>

#include <include/reshade.hpp>

#include <embed/shaders.h>

#include "../../../utils/state.hpp"
#include "../ao/ao_full.hpp"
#include "../ao/sky_occlusion.hpp"
#include "../core/compute_backup.hpp"
#include "../core/d3d11_state_backup.hpp"
#include "../shared.h"
#include "./rain_light.hpp"
#include "./snow.hpp"

namespace puddles {

using Microsoft::WRL::ComPtr;

// PS slots of the composite's G-buffer 0, 1, 2 and 4: the ones puddles_apply writes, in its order.
inline constexpr std::array<UINT, 4> COMPOSITE_SLOTS = {5u, 6u, 7u, 9u};
inline constexpr uint32_t WORLD_MAP_SIZE = 512u;  // puddles_common.hlsli
inline constexpr float SNOW_DEBUG_VIEW = 4.f;  // custom_puddle_debug
inline constexpr uint32_t MAX_IDLE_PRESENTS = 8u;  // without the scene, other windows count too
// What the shaders read of the velocity pass' constants (puddles_camera.hlsli): camera (b0), screen size (b1).
inline constexpr std::array<UINT, 2> SCENE_CONSTANT_BYTES = {22u * 16u, 2u * 16u};
// Slots of the rain's pixel shaders (rain_cover.hlsli) that no shader of the game uses.
inline constexpr UINT RAIN_CONSTANTS_SLOT = 12u;
inline constexpr UINT RAIN_VIEWS_SLOT = 23u;  // cover height, cover tile, mask, ground, light of the lamps
inline constexpr size_t RAIN_VIEW_COUNT = 5u;
inline constexpr UINT RAIN_SAMPLER_SLOT = 10u;
inline constexpr float RIPPLE_FADE_SECONDS = 2.f;
inline constexpr float RIPPLE_TIME_WRAP = 64.f;  // seconds, rain_ripples.hlsli counts on it
inline constexpr UINT SKY_VISIBILITY_SLOT = 1u;  // CS slot of the velocity pass' G-buffer 3
inline constexpr float SNOW_SECONDS = 90.f;  // from bare ground to a full cover, and back
inline constexpr float SNOW_PAUSE = 10.f;  // seconds without flakes until it melts: their place may not see the sky
// In one draw: 100 to 1000 in every trace of snow. Not what tells snow from leaves and the like, their shaders do.
inline constexpr uint32_t MIN_FLAKES = 32u;
inline constexpr float PUDDLE_SECONDS = 60.f;  // in another place, until the puddles are as large as it is wet
// A loading screen: the game's passes go on, but without anything to draw (1 indexed draw before the velocity pass
// in every trace of one, 625 in the emptiest room).
inline constexpr uint32_t MIN_SCENE_DRAWS = 16u;
inline constexpr uint32_t LOADING_SCENES = 3u;  // empty ones in a row
// The camera moved farther than this in a frame, in meters: a teleport or a far cut of a cutscene, other ground.
inline constexpr float CAMERA_JUMP = 50.f;
inline constexpr UINT CAMERA_ROWS_OFFSET = 3u * 16u;  // of the camera (b0): 3 rows, their .w is its place
inline constexpr UINT CAMERA_ROWS_BYTES = 3u * 16u;
inline constexpr float WATER_ROUGHNESS = 0.04f;  // below SSR_MIRROR_ROUGHNESS (ssr_common.hlsli)

struct State {
  reshade::api::device* device = nullptr;  // first D3D11 device, see ao_full::State
  reshade::api::swapchain* swapchain = nullptr;  // the game's: the first to present, Dalamud's windows have others
  reshade::api::pipeline cover_pass = {0u};
  reshade::api::pipeline ground_pass = {0u};
  reshade::api::pipeline measure_pass = {0u};
  reshade::api::pipeline flatness_pass = {0u};
  reshade::api::pipeline mask_pass = {0u};
  reshade::api::pipeline water_pass = {0u};
  reshade::api::pipeline snow_roofs_pass = {0u};
  reshade::api::pipeline snow_pass = {0u};
  ComPtr<ID3D11VertexShader> vertex_shader;
  ComPtr<ID3D11PixelShader> pixel_shader;
  ComPtr<ID3D11BlendState> blend;
  ComPtr<ID3D11PixelShader> snow_pixel_shader;
  ComPtr<ID3D11BlendState> snow_blend;

  std::array<ComPtr<ID3D11ShaderResourceView>, COMPOSITE_SLOTS.size()> gbuffer;
  std::array<ComPtr<ID3D11RenderTargetView>, COMPOSITE_SLOTS.size()> gbuffer_targets;

  ao_full::Texture cover_height;
  ao_full::Texture cover_tile;
  ao_full::Texture ground;
  ao_full::Texture ground_candidates;
  ao_full::Texture flatness;
  ao_full::Texture water;
  ao_full::Texture mask;
  ao_full::Texture ripples;
  ao_full::Texture snow_mask;
  ao_full::Texture snow_roofs;
  ao_full::Texture snow_roofs_seen;
  ao_full::Texture snow_roofs_tile;
  // From the velocity pass to the water pass behind it: the scene's depth (null: nothing to measure).
  ComPtr<ID3D11ShaderResourceView> scene_depth;
  // Copy of its constants for the passes behind it (b0, then b1): the game writes others into the same
  // buffers in between.
  ComPtr<ID3D11Buffer> scene_constants;
  bool scene_constants_ready = false;
  std::array<ComPtr<ID3D11Buffer>, 4> camera_readback;  // ring, read when it comes around again
  uint32_t camera_copies = 0u;
  std::array<float, 3> camera = {};  // its place, a few frames ago
  bool has_camera = false;
  uint32_t width = 0u;  // of the scene (velocity buffer) and the mask
  uint32_t height = 0u;
  uint32_t idle_presents = 0u;  // since the last scene
  bool ran_this_frame = false;
  uint32_t indexed_draws = 0u;  // since the last present
  uint32_t empty_scenes = 0u;  // in a row
  bool has_covers = false;  // from the masks to the end of the scene, also across other windows' presents
  uint32_t frame = 0u;
  std::chrono::steady_clock::time_point last_run;
  std::chrono::steady_clock::time_point last_rain;  // last draw of the game's rain
  float rain = 0.f;  // 0..1, follows it
  float puddles = 0.f;  // 0..1, how far they have grown in this place; the game's wetness does the rest
  std::chrono::steady_clock::time_point last_snow;  // last draw of the game's flakes
  bool snowing = false;  // for the last SNOW_PAUSE seconds
  float snow = 0.f;  // 0..1, how much of it lies on the ground
  bool rain_cover_bound = false;
  ComPtr<ID3D11SamplerState> rain_sampler;  // the game's at RAIN_SAMPLER_SLOT, meanwhile
};

inline State state;
inline ShaderInjectData* injection = nullptr;
inline float setting_enabled = 0.f;
inline float setting_amount = 0.4f;
inline float setting_ripples = 0.5f;
inline float setting_snow = 0.f;
inline float setting_snow_amount = 0.8f;

inline bool PuddlesEnabled() {
  return setting_enabled != 0.f;
}

inline bool SnowEnabled() {
  return setting_snow != 0.f;
}

inline bool Enabled() {
  return PuddlesEnabled() || SnowEnabled();
}

// The scene's mask for the debug view (unbound: none).
inline reshade::api::resource_view DebugView() {
  if (state.idle_presents >= MAX_IDLE_PRESENTS) return {0u};
  if (injection->custom_puddle_debug != SNOW_DEBUG_VIEW) return state.mask.srv;
  return injection->custom_snow_level > 0.f ? state.snow_mask.srv : reshade::api::resource_view{0u};
}

// What covers the ground this frame, for the parallax relief's sun shadows: puddles_mask and snow_mask, null: none.
inline std::array<ID3D11ShaderResourceView*, 2> CoverViews() {
  if (!state.has_covers) return {};
  return {
      reinterpret_cast<ID3D11ShaderResourceView*>(state.mask.srv.handle),
      (injection->custom_snow_level > 0.f ? reinterpret_cast<ID3D11ShaderResourceView*>(state.snow_mask.srv.handle)
                                          : nullptr),
  };
}

inline void ReleaseGameViews() {
  state.gbuffer = {};
  state.gbuffer_targets = {};
  state.scene_depth.Reset();
  state.scene_constants_ready = false;
}

inline void ReleaseWorldMaps(reshade::api::device* device) {
  ao_full::DestroyTexture(device, state.cover_height);
  ao_full::DestroyTexture(device, state.cover_tile);
  ao_full::DestroyTexture(device, state.ground);
  ao_full::DestroyTexture(device, state.ground_candidates);
  ao_full::DestroyTexture(device, state.flatness);
  ao_full::DestroyTexture(device, state.water);
  ao_full::DestroyTexture(device, state.snow_roofs);
  ao_full::DestroyTexture(device, state.snow_roofs_seen);
  ao_full::DestroyTexture(device, state.snow_roofs_tile);
}

inline void ReleaseTextures(reshade::api::device* device) {
  ReleaseGameViews();
  // The next scene may be elsewhere: with the last one's places its new maps would be made twice.
  state.camera_copies = 0u;
  state.has_camera = false;
  ReleaseWorldMaps(device);
  ao_full::DestroyTexture(device, state.mask);
  ao_full::DestroyTexture(device, state.ripples);
  ao_full::DestroyTexture(device, state.snow_mask);
  state.width = 0u;
  state.height = 0u;
  state.ran_this_frame = false;
  state.has_covers = false;
}

// Remembers the scene's G-buffer for the next frame. The character window's preview draws the same
// composite with its own, smaller one.
inline void OnBackgroundCompositeDraw(reshade::api::command_list* cmd_list) {
  if (!Enabled() || cmd_list->get_device() != state.device) return;
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  std::array<ComPtr<ID3D11ShaderResourceView>, COMPOSITE_SLOTS.size()> views;
  for (size_t i = 0u; i < views.size(); ++i) {
    context->PSGetShaderResources(COMPOSITE_SLOTS[i], 1u, &views[i]);
    if (views[i] == nullptr) return;
  }
  if (views == state.gbuffer) return;

  ComPtr<ID3D11Device> device;
  context->GetDevice(&device);
  std::array<ComPtr<ID3D11RenderTargetView>, COMPOSITE_SLOTS.size()> targets;
  for (size_t i = 0u; i < views.size(); ++i) {
    ComPtr<ID3D11Resource> resource;
    views[i]->GetResource(&resource);
    ComPtr<ID3D11Texture2D> texture;
    if (FAILED(resource.As(&texture))) return;
    D3D11_TEXTURE2D_DESC desc;
    texture->GetDesc(&desc);
    if (desc.Width != state.width || desc.Height != state.height) return;
    D3D11_SHADER_RESOURCE_VIEW_DESC view_desc;
    views[i]->GetDesc(&view_desc);
    const D3D11_RENDER_TARGET_VIEW_DESC target_desc = {
        .Format = view_desc.Format,
        .ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D,
    };
    if (FAILED(device->CreateRenderTargetView(resource.Get(), &target_desc, &targets[i]))) {
      ReleaseGameViews();  // the ones from before are no longer the scene's
      return;
    }
  }
  state.gbuffer = std::move(views);
  state.gbuffer_targets = std::move(targets);
}

// Copies the velocity pass' constants (CS b0, b1).
inline bool CopySceneConstants(ID3D11DeviceContext* context) {
  ComPtr<ID3D11DeviceContext1> context1;
  context->QueryInterface(IID_PPV_ARGS(&context1));
  if (state.scene_constants == nullptr) {
    ComPtr<ID3D11Device> device;
    context->GetDevice(&device);
    const D3D11_BUFFER_DESC desc = {
        .ByteWidth = SCENE_CONSTANT_BYTES[0] + SCENE_CONSTANT_BYTES[1],
        .Usage = D3D11_USAGE_DEFAULT,
        .BindFlags = D3D11_BIND_CONSTANT_BUFFER,
    };
    if (FAILED(device->CreateBuffer(&desc, nullptr, &state.scene_constants))) return false;
  }
  UINT offset = 0u;
  for (UINT slot = 0u; slot < SCENE_CONSTANT_BYTES.size(); ++slot) {
    ComPtr<ID3D11Buffer> source;
    UINT first_constant = 0u;
    UINT num_constants = 0u;
    if (context1 != nullptr) {
      context1->CSGetConstantBuffers1(slot, 1u, &source, &first_constant, &num_constants);
    } else {
      context->CSGetConstantBuffers(slot, 1u, &source);
    }
    if (source == nullptr) return false;
    D3D11_BUFFER_DESC source_desc;
    source->GetDesc(&source_desc);
    const UINT begin = first_constant * 16u;
    const UINT end = begin + SCENE_CONSTANT_BYTES[slot];
    if (end > source_desc.ByteWidth || (num_constants != 0u && num_constants * 16u < SCENE_CONSTANT_BYTES[slot])) {
      return false;
    }
    const D3D11_BOX box = {.left = begin, .top = 0u, .front = 0u, .right = end, .bottom = 1u, .back = 1u};
    context->CopySubresourceRegion(state.scene_constants.Get(), 0u, offset, 0u, 0u, source.Get(), 0u, &box);
    offset += SCENE_CONSTANT_BYTES[slot];
  }
  return true;
}

// The camera's place out of the scene constants into the ring.
inline void CopyCamera(ID3D11DeviceContext* context) {
  auto& readback = state.camera_readback[state.camera_copies % state.camera_readback.size()];
  if (readback == nullptr) {
    ComPtr<ID3D11Device> device;
    context->GetDevice(&device);
    const D3D11_BUFFER_DESC desc = {
        .ByteWidth = CAMERA_ROWS_BYTES,
        .Usage = D3D11_USAGE_STAGING,
        .CPUAccessFlags = D3D11_CPU_ACCESS_READ,
    };
    if (FAILED(device->CreateBuffer(&desc, nullptr, &readback))) return;
  }
  constexpr D3D11_BOX ROWS = {
      .left = CAMERA_ROWS_OFFSET,
      .top = 0u,
      .front = 0u,
      .right = CAMERA_ROWS_OFFSET + CAMERA_ROWS_BYTES,
      .bottom = 1u,
      .back = 1u,
  };
  context->CopySubresourceRegion(readback.Get(), 0u, 0u, 0u, 0u, state.scene_constants.Get(), 0u, &ROWS);
  ++state.camera_copies;
}

// Reads the ring's oldest copy, not waited for. Whether the camera is in another place than in the one before.
inline bool CameraJumped(ID3D11DeviceContext* context) {
  if (state.camera_copies < state.camera_readback.size()) return false;
  auto* readback = state.camera_readback[state.camera_copies % state.camera_readback.size()].Get();
  D3D11_MAPPED_SUBRESOURCE mapped = {};
  if (FAILED(context->Map(readback, 0u, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped))) return false;
  std::array<float, CAMERA_ROWS_BYTES / sizeof(float)> rows;
  std::memcpy(rows.data(), mapped.pData, CAMERA_ROWS_BYTES);
  context->Unmap(readback, 0u);
  const std::array<float, 3> camera = {rows[3], rows[7], rows[11]};
  const float distance = std::hypot(camera[0] - state.camera[0], camera[1] - state.camera[1],
                                    camera[2] - state.camera[2]);
  if (!std::isfinite(distance)) return false;
  const bool has_jumped = state.has_camera && distance > CAMERA_JUMP;
  state.camera = camera;
  state.has_camera = true;
  return has_jumped;
}

// Behind the game's velocity pass 0x4C699FFE: camera (b0), screen size (b1), depth (t0) and the
// velocity buffer (u0) are still bound.
inline void OnVelocityPassDrawn(reshade::api::command_list* cmd_list) {
  if (cmd_list->get_device() != state.device || state.ran_this_frame) return;
  // Still set after a frame without the tone map.
  state.has_covers = false;
  state.scene_depth.Reset();
  state.scene_constants_ready = false;
  rain_light::EndScene();
  if (state.indexed_draws < MIN_SCENE_DRAWS) {
    if (++state.empty_scenes == LOADING_SCENES) {
      reshade::log::message(reshade::log::level::info, "ffxiv: loading screen, puddles and snow start over");
      ReleaseTextures(cmd_list->get_device());
      state.rain = 0.f;
      state.puddles = 0.f;
      state.snow = 0.f;
      state.last_snow = {};
      state.snowing = false;
    }
    return;
  }
  state.empty_scenes = 0u;

  // The weather goes on while both effects are off: switched on, they are as far as they would be.
  const auto now = std::chrono::steady_clock::now();
  const float seconds = std::chrono::duration<float>(now - state.last_run).count();
  state.last_run = now;
  const float fade = seconds / RIPPLE_FADE_SECONDS;
  const bool raining = now - state.last_rain < std::chrono::milliseconds(250);
  state.rain = std::clamp(state.rain + (raining ? fade : -fade), 0.f, 1.f);
  // Clamped: nothing grows or melts while the game doesn't draw (minimized).
  injection->custom_puddle_seconds = std::min(seconds, 0.1f);
  injection->custom_puddle_time = std::fmod(injection->custom_puddle_time + injection->custom_puddle_seconds,
                                            RIPPLE_TIME_WRAP);
  state.puddles = std::min(state.puddles + (injection->custom_puddle_seconds / PUDDLE_SECONDS), 1.f);
  state.snowing = std::chrono::duration<float>(now - state.last_snow).count() < SNOW_PAUSE;
  const float snow_step = injection->custom_puddle_seconds / SNOW_SECONDS;
  state.snow = std::clamp(state.snow + (state.snowing ? snow_step : -snow_step), 0.f, 1.f);
  if (!Enabled() && !rain_light::Enabled()) return;

  if (state.cover_pass.handle == 0u || state.ground_pass.handle == 0u || state.measure_pass.handle == 0u
      || state.water_pass.handle == 0u || state.vertex_shader == nullptr
      || ao_full::state.constants_layout.handle == 0u) {
    return;
  }
  auto* device = cmd_list->get_device();
  const auto velocity = renodx::utils::state::GetBoundResourceView(
      cmd_list, reshade::api::shader_stage::compute, reshade::api::descriptor_type::unordered_access_view, 0u);
  if (velocity.handle == 0u) return;
  const auto desc = device->get_resource_desc(device->get_resource_from_view(velocity));
  if (desc.texture.width != state.width || desc.texture.height != state.height) {
    ReleaseTextures(device);
    state.width = desc.texture.width;
    state.height = desc.texture.height;
  }
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  rain_light::BeginScene(state.rain > 0.f || state.snowing, state.width, state.height);
  if (!Enabled()) {
    injection->custom_puddle_ripples = 0.f;
    state.scene_constants_ready = CopySceneConstants(context);
    state.ran_this_frame = true;
    return;
  }
  if (CameraJumped(context)) {
    ReleaseWorldMaps(device);
  }
  if (state.ground.uav.handle == 0u) {
    if (!ao_full::CreateTexture(device, WORLD_MAP_SIZE, WORLD_MAP_SIZE, reshade::api::format::r32_uint, state.ground)
        || !ao_full::CreateTexture(device, WORLD_MAP_SIZE, WORLD_MAP_SIZE, reshade::api::format::r32_uint,
                                   state.ground_candidates)
        || !ao_full::CreateTexture(device, WORLD_MAP_SIZE, WORLD_MAP_SIZE, reshade::api::format::r32_uint,
                                   state.flatness)
        || !ao_full::CreateTexture(device, WORLD_MAP_SIZE, WORLD_MAP_SIZE, reshade::api::format::r32_uint,
                                   state.water)) {
      ReleaseTextures(device);
      return;
    }
    state.idle_presents = MAX_IDLE_PRESENTS;  // clears the new maps
  }
  // The textures in the scene's size only for what is switched on. What fails here doesn't stop the other effect.
  bool has_puddles = PuddlesEnabled() && state.flatness_pass.handle != 0u && state.mask_pass.handle != 0u
                     && state.pixel_shader != nullptr && state.blend != nullptr;
  if (has_puddles && state.ripples.uav.handle == 0u) {
    has_puddles = ao_full::CreateTexture(device, state.width, state.height, reshade::api::format::r8g8b8a8_unorm,
                                         state.mask)
                  && ao_full::CreateTexture(device, state.width, state.height, reshade::api::format::r8g8_snorm,
                                            state.ripples);
  }
  if (!has_puddles) {
    ao_full::DestroyTexture(device, state.mask);
    ao_full::DestroyTexture(device, state.ripples);
  }
  bool has_snow = SnowEnabled() && state.snow_roofs_pass.handle != 0u && state.snow_pass.handle != 0u
                  && state.snow_pixel_shader != nullptr && state.snow_blend != nullptr;
  if (has_snow && state.snow_mask.uav.handle == 0u) {
    has_snow = ao_full::CreateTexture(device, state.width, state.height, reshade::api::format::r8g8b8a8_unorm,
                                      state.snow_mask);
  }
  if (!has_snow) {
    ao_full::DestroyTexture(device, state.snow_mask);
  }
  if (state.gbuffer_targets[0] == nullptr) return;  // from this frame's composite on

  // The game's bindings back at the end, also behind the draw: binding the G-buffer as render targets
  // takes it off the compute slots the game reads it at.
  const ComputeBackup compute_backup(cmd_list);
  state.scene_depth.Reset();
  state.scene_constants_ready = CopySceneConstants(context);
  if (state.scene_constants_ready) {
    CopyCamera(context);
    context->CSGetShaderResources(0u, 1u, &state.scene_depth);
  }
  state.frame = (state.frame + 1u) % 240u;  // whole rounds of all patterns the shaders take from it
  injection->custom_puddle_frame = static_cast<float>(state.frame);
  injection->custom_puddle_ripples = (has_puddles ? setting_ripples * state.rain : 0.f);
  injection->custom_puddle_amount = setting_amount * state.puddles;
  ComPtr<ID3D11ShaderResourceView> sky_visibility;
  context->CSGetShaderResources(SKY_VISIBILITY_SLOT, 1u, &sky_visibility);
  const bool draw_snow = has_snow && state.snow > 0.f && sky_visibility != nullptr;
  injection->custom_snow_level = (draw_snow ? setting_snow_amount * state.snow : 0.f);
  {
    auto to_view = [](const ComPtr<ID3D11ShaderResourceView>& view) {
      return reshade::api::resource_view{reinterpret_cast<uint64_t>(view.Get())};
    };
    // Maps in the cells of the height map, new after a loading screen: the next zone has other roofs.
    auto prepare_maps = [&](bool enabled, std::initializer_list<ao_full::Texture*> heights, ao_full::Texture* tiles) {
      if (enabled && tiles->uav.handle != 0u && state.idle_presents < MAX_IDLE_PRESENTS) return;
      auto destroy_maps = [&] {
        ao_full::DestroyTexture(device, *tiles);
        for (auto* height : heights) {
          ao_full::DestroyTexture(device, *height);
        }
      };
      destroy_maps();
      if (!enabled) return;
      bool created = ao_full::CreateTexture(device, WORLD_MAP_SIZE, WORLD_MAP_SIZE, reshade::api::format::r32_uint,
                                            *tiles);
      for (auto* height : heights) {
        created = created && ao_full::CreateTexture(device, WORLD_MAP_SIZE, WORLD_MAP_SIZE,
                                                    reshade::api::format::r32_float, *height);
      }
      if (!created) {
        destroy_maps();
        return;
      }
      constexpr std::array<uint32_t, 4> NO_TILE = {};
      cmd_list->clear_unordered_access_view_uint(tiles->uav, NO_TILE.data());
    };
    prepare_maps(injection->custom_puddle_dry != 0.f && sky_occlusion::Enabled(), {&state.cover_height},
                 &state.cover_tile);
    prepare_maps(has_snow && sky_occlusion::Enabled(), {&state.snow_roofs, &state.snow_roofs_seen},
                 &state.snow_roofs_tile);
    if (sky_occlusion::HeightMapReady()) {  // without one (no sun or moon) the maps keep what they know
      ao_full::PushSrvs(cmd_list, 20u, {sky_occlusion::state.sky_data_srv, sky_occlusion::state.near_map.srv});
      if (state.snow_roofs_tile.uav.handle != 0u) {
        ao_full::PushUavs(cmd_list, 0u,
                          {state.snow_roofs.uav, state.snow_roofs_seen.uav, state.snow_roofs_tile.uav});
        ao_full::Dispatch(cmd_list, state.snow_roofs_pass, WORLD_MAP_SIZE, WORLD_MAP_SIZE);
      }
      if (state.cover_tile.uav.handle != 0u) {
        ao_full::PushUavs(cmd_list, 0u, {state.cover_height.uav, state.cover_tile.uav, {0u}});
        ao_full::Dispatch(cmd_list, state.cover_pass, WORLD_MAP_SIZE, WORLD_MAP_SIZE);
      }
      ao_full::PushUavs(cmd_list, 0u, {{0u}, {0u}, {0u}});
    }
    if (state.idle_presents >= MAX_IDLE_PRESENTS) {
      // New maps. Ground (with its candidates) and water map:
      constexpr std::array<uint32_t, 4> GROUND_EMPTY = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
      constexpr std::array<uint32_t, 4> FLATNESS_EMPTY = {};
      cmd_list->clear_unordered_access_view_uint(state.ground.uav, GROUND_EMPTY.data());
      cmd_list->clear_unordered_access_view_uint(state.ground_candidates.uav, GROUND_EMPTY.data());
      cmd_list->clear_unordered_access_view_uint(state.water.uav, GROUND_EMPTY.data());
      cmd_list->clear_unordered_access_view_uint(state.flatness.uav, FLATNESS_EMPTY.data());
    }
    state.idle_presents = 0u;
    ao_full::PushSrvs(cmd_list, 20u, {to_view(state.gbuffer[0]), {0u}});
    ao_full::PushUavs(cmd_list, 0u, {state.ground.uav, state.flatness.uav, state.ground_candidates.uav});
    ao_full::Dispatch(cmd_list, state.ground_pass, (state.width + 3u) / 4u, (state.height + 3u) / 4u);
    ao_full::Dispatch(cmd_list, state.measure_pass, WORLD_MAP_SIZE, WORLD_MAP_SIZE);
    if (has_puddles) {
      ao_full::Dispatch(cmd_list, state.flatness_pass, WORLD_MAP_SIZE, WORLD_MAP_SIZE);
    }
    ao_full::PushUavs(cmd_list, 0u, {{0u}, {0u}, {0u}});
    ao_full::PushSrvs(cmd_list, 21u, {to_view(state.gbuffer[1]), to_view(state.gbuffer[3]), state.cover_height.srv,
                                      state.cover_tile.srv, state.flatness.srv, state.water.srv, state.ground.srv,
                                      to_view(sky_visibility)});
    if (has_puddles) {
      ao_full::PushUavs(cmd_list, 0u, {state.mask.uav, state.ripples.uav});
      ao_full::Dispatch(cmd_list, state.mask_pass, state.width, state.height);
      ao_full::PushUavs(cmd_list, 0u, {{0u}, {0u}});
    }
    if (draw_snow) {
      ao_full::PushSrvs(cmd_list, 23u, {state.snow_roofs.srv, state.snow_roofs_tile.srv, to_view(sky_visibility)});
      ao_full::PushUavs(cmd_list, 0u, {state.snow_mask.uav});
      ao_full::Dispatch(cmd_list, state.snow_pass, state.width, state.height);
      ao_full::PushUavs(cmd_list, 0u, {{0u}});
    }
    ao_full::PushSrvs(cmd_list, 20u, {{0u}, {0u}, {0u}, {0u}, {0u}, {0u}, {0u}, {0u}, {0u}});
  }

  const D3D11StateBackup state_backup(context);
  const D3D11_VIEWPORT viewport = {0.f, 0.f, static_cast<float>(state.width), static_cast<float>(state.height), 0.f, 1.f};
  std::array<ID3D11RenderTargetView*, COMPOSITE_SLOTS.size()> targets;
  for (size_t i = 0u; i < targets.size(); ++i) {
    targets[i] = state.gbuffer_targets[i].Get();
  }
  context->IASetInputLayout(nullptr);
  context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  context->VSSetShader(state.vertex_shader.Get(), nullptr, 0u);
  context->HSSetShader(nullptr, nullptr, 0u);
  context->DSSetShader(nullptr, nullptr, 0u);
  context->GSSetShader(nullptr, nullptr, 0u);
  context->RSSetState(nullptr);
  context->RSSetViewports(1u, &viewport);
  context->OMSetRenderTargets(static_cast<UINT>(targets.size()), targets.data(), nullptr);
  context->OMSetDepthStencilState(nullptr, 0u);
  if (has_puddles) {
    const std::array<ID3D11ShaderResourceView*, 2> puddle_views = {
        reinterpret_cast<ID3D11ShaderResourceView*>(state.mask.srv.handle),
        reinterpret_cast<ID3D11ShaderResourceView*>(state.ripples.srv.handle),
    };
    constexpr std::array<float, 4> BLEND_FACTOR = {WATER_ROUGHNESS, WATER_ROUGHNESS, WATER_ROUGHNESS, WATER_ROUGHNESS};
    context->OMSetBlendState(state.blend.Get(), BLEND_FACTOR.data(), 0xFFFFFFFFu);
    context->PSSetShader(state.pixel_shader.Get(), nullptr, 0u);
    context->PSSetShaderResources(0u, static_cast<UINT>(puddle_views.size()), puddle_views.data());
    context->Draw(3u, 0u);
  }
  if (draw_snow) {
    auto* snow_view = reinterpret_cast<ID3D11ShaderResourceView*>(state.snow_mask.srv.handle);
    context->OMSetBlendState(state.snow_blend.Get(), nullptr, 0xFFFFFFFFu);
    context->PSSetShader(state.snow_pixel_shader.Get(), nullptr, 0u);
    context->PSSetShaderResources(0u, 1u, &snow_view);
    context->Draw(3u, 0u);
  }
  state.ran_this_frame = true;
  state.has_covers = true;
}

// Behind the game's depth copies 0xC47369C6. Three a frame: twice the scene, then the scene with the water
// drawn over it, before hair and glass.
inline void OnDepthCopyDrawn(reshade::api::command_list* cmd_list) {
  if (!Enabled() || cmd_list->get_device() != state.device || state.scene_depth == nullptr) return;
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  ComPtr<ID3D11ShaderResourceView> water_depth;
  context->PSGetShaderResources(0u, 1u, &water_depth);
  if (water_depth == nullptr) return;
  ComPtr<ID3D11Resource> source;
  ComPtr<ID3D11Resource> scene;
  water_depth->GetResource(&source);
  state.scene_depth->GetResource(&scene);
  if (source == scene) return;
  ComPtr<ID3D11Texture2D> source_texture;
  ComPtr<ID3D11Texture2D> scene_texture;
  if (FAILED(source.As(&source_texture)) || FAILED(scene.As(&scene_texture))) return;
  D3D11_TEXTURE2D_DESC source_desc;
  D3D11_TEXTURE2D_DESC scene_desc;
  source_texture->GetDesc(&source_desc);
  scene_texture->GetDesc(&scene_desc);
  if (source_desc.Width != scene_desc.Width || source_desc.Height != scene_desc.Height) return;  // character window

  const ComputeBackup compute_backup(cmd_list);
  context->CSSetConstantBuffers(0u, 1u, state.scene_constants.GetAddressOf());
  context->CSSetShaderResources(0u, 1u, water_depth.GetAddressOf());
  context->CSSetShaderResources(21u, 1u, state.scene_depth.GetAddressOf());
  ao_full::PushUavs(cmd_list, 0u, {state.water.uav});
  ao_full::Dispatch(cmd_list, state.water_pass, (state.width + 1u) / 2u, (state.height + 1u) / 2u);
  ao_full::PushUavs(cmd_list, 0u, {{0u}});
  ao_full::PushSrvs(cmd_list, 21u, {{0u}});
  state.scene_depth.Reset();
}

// The game's rain with its splashes and its snow (materials/rain/, materials/snow/): behind the puddle passes,
// they end under the roofs of the cover map, splashes on the puddles too when those have rings.
inline bool BindRainCover(reshade::api::command_list* cmd_list) {
  state.rain_cover_bound = false;
  if (cmd_list->get_device() != state.device || !state.scene_constants_ready) return true;
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  if (!rain_light::DrawsIntoScene(context, state.width, state.height)) return true;  // not the scene's camera
  rain_light::Build(cmd_list, state.scene_constants.Get());
  if (state.cover_tile.srv.handle == 0u && injection->custom_puddle_ripples == 0.f && !rain_light::state.has_grid) {
    return true;
  }

  const std::array<ID3D11ShaderResourceView*, RAIN_VIEW_COUNT> views = {
      reinterpret_cast<ID3D11ShaderResourceView*>(state.cover_height.srv.handle),
      reinterpret_cast<ID3D11ShaderResourceView*>(state.cover_tile.srv.handle),
      reinterpret_cast<ID3D11ShaderResourceView*>(state.mask.srv.handle),
      reinterpret_cast<ID3D11ShaderResourceView*>(state.ground.srv.handle),
      (rain_light::state.has_grid ? rain_light::state.grid_view.Get() : nullptr),
  };
  context->PSGetSamplers(RAIN_SAMPLER_SLOT, 1u, state.rain_sampler.ReleaseAndGetAddressOf());
  context->PSSetSamplers(RAIN_SAMPLER_SLOT, 1u, rain_light::state.sampler.GetAddressOf());
  context->PSSetConstantBuffers(RAIN_CONSTANTS_SLOT, 1u, state.scene_constants.GetAddressOf());
  context->PSSetShaderResources(RAIN_VIEWS_SLOT, static_cast<UINT>(views.size()), views.data());
  state.rain_cover_bound = true;
  return true;
}

inline bool OnRainDraw(reshade::api::command_list* cmd_list) {
  if (cmd_list->get_device() == state.device) {
    state.last_rain = std::chrono::steady_clock::now();
  }
  return BindRainCover(cmd_list);
}

inline bool OnDrawIndexed(reshade::api::command_list* cmd_list, uint32_t, uint32_t instance_count, uint32_t, int32_t,
                          uint32_t) {
  if (cmd_list->get_device() != state.device) return false;
  ++state.indexed_draws;
  if (instance_count < MIN_FLAKES) return false;
  const uint32_t hash =
      renodx::utils::state::GetCurrentShaderHash(cmd_list, reshade::api::pipeline_stage::pixel_shader);
  if (std::ranges::none_of(snow::kShaders, [hash](const auto& shader) { return shader.first == hash; })) return false;
  const auto now = std::chrono::steady_clock::now();
  if (std::chrono::duration<float>(now - state.last_snow).count() >= SNOW_PAUSE) {
    reshade::log::message(reshade::log::level::info,
                          std::format("ffxiv: it snows, {} flakes a draw", instance_count).c_str());
  }
  state.last_snow = now;
  return false;
}

// The flakes of the first scene stay the game's.
inline bool OnSnowDraw(reshade::api::command_list* cmd_list) {
  if (!state.snowing) return true;
  return BindRainCover(cmd_list);
}

inline bool ReplaceRain(reshade::api::command_list*) {
  return state.rain_cover_bound;
}

inline void OnRainDrawn(reshade::api::command_list* cmd_list) {
  if (!state.rain_cover_bound) return;
  state.rain_cover_bound = false;
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  ID3D11Buffer* no_buffer = nullptr;
  constexpr std::array<ID3D11ShaderResourceView*, RAIN_VIEW_COUNT> NO_VIEWS = {};
  context->PSSetConstantBuffers(RAIN_CONSTANTS_SLOT, 1u, &no_buffer);
  context->PSSetShaderResources(RAIN_VIEWS_SLOT, static_cast<UINT>(NO_VIEWS.size()), NO_VIEWS.data());
  context->PSSetSamplers(RAIN_SAMPLER_SLOT, 1u, state.rain_sampler.GetAddressOf());
  state.rain_sampler.Reset();
}

// The end of the scene, behind all weather: the next one has another camera, also if its velocity pass is
// missing. Not at the present, other windows have their own.
inline void OnToneMapDrawn() {
  state.has_covers = false;
  state.scene_depth.Reset();
  state.scene_constants_ready = false;
  rain_light::EndScene();
}

inline void OnDestroySwapchain(reshade::api::swapchain* swapchain, bool resize) {
  if (swapchain == state.swapchain && !resize) {
    state.swapchain = nullptr;
  }
}

inline void OnPresent(reshade::api::command_queue*, reshade::api::swapchain* swapchain, const reshade::api::rect*,
                      const reshade::api::rect*, uint32_t, const reshade::api::rect*) {
  if (state.device == nullptr || swapchain->get_device() != state.device) return;
  if (state.swapchain == nullptr) {
    state.swapchain = swapchain;
  }
  if (swapchain != state.swapchain) return;  // another window's, may come in the middle of the scene
  state.ran_this_frame = false;
  state.indexed_draws = 0u;
  if (state.idle_presents < MAX_IDLE_PRESENTS && ++state.idle_presents == MAX_IDLE_PRESENTS) {
    // A loading screen: the next zone has other ground, and the next scene may have another G-buffer of the
    // same size. New maps instead of cleared ones: on an RX 7900 XTX the ground map kept its content when it
    // was cleared to the same value a second time (test program; not on WARP).
    ReleaseTextures(state.device);
  }
  if (!Enabled() && state.width != 0u) {
    ReleaseTextures(state.device);
  }
}

inline void OnInitDevice(reshade::api::device* device) {
  if (device->get_api() != reshade::api::device_api::d3d11 || state.device != nullptr) return;
  state.device = device;
  state.cover_pass = ao_full::CreateComputePipeline(device, __puddles_cover);
  state.ground_pass = ao_full::CreateComputePipeline(device, __puddles_ground);
  state.measure_pass = ao_full::CreateComputePipeline(device, __puddles_measure);
  state.flatness_pass = ao_full::CreateComputePipeline(device, __puddles_flatness);
  state.mask_pass = ao_full::CreateComputePipeline(device, __puddles_mask);
  state.water_pass = ao_full::CreateComputePipeline(device, __puddles_water);
  state.snow_roofs_pass = ao_full::CreateComputePipeline(device, __snow_roofs);
  state.snow_pass = ao_full::CreateComputePipeline(device, __snow_mask);

  auto* native = reinterpret_cast<ID3D11Device*>(device->get_native());
  native->CreateVertexShader(__final_vertex_shader.data(), __final_vertex_shader.size(), nullptr, &state.vertex_shader);
  native->CreatePixelShader(__puddles_apply.data(), __puddles_apply.size(), nullptr, &state.pixel_shader);
  native->CreatePixelShader(__snow_apply.data(), __snow_apply.size(), nullptr, &state.snow_pixel_shader);

  constexpr auto COLOR = static_cast<UINT8>(D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN
                                            | D3D11_COLOR_WRITE_ENABLE_BLUE);
  const D3D11_RENDER_TARGET_BLEND_DESC blend_normal = {
      .BlendEnable = TRUE,
      .SrcBlend = D3D11_BLEND_SRC_ALPHA,
      .DestBlend = D3D11_BLEND_INV_SRC_ALPHA,
      .BlendOp = D3D11_BLEND_OP_ADD,
      .SrcBlendAlpha = D3D11_BLEND_ZERO,
      .DestBlendAlpha = D3D11_BLEND_ONE,
      .BlendOpAlpha = D3D11_BLEND_OP_ADD,
      .RenderTargetWriteMask = COLOR,
  };
  // Roughness (.y) to the blend factor by the share in the color, wetness (.w) scaled by 1 - alpha.
  const D3D11_RENDER_TARGET_BLEND_DESC blend_material = {
      .BlendEnable = TRUE,
      .SrcBlend = D3D11_BLEND_BLEND_FACTOR,
      .DestBlend = D3D11_BLEND_INV_SRC_COLOR,
      .BlendOp = D3D11_BLEND_OP_ADD,
      .SrcBlendAlpha = D3D11_BLEND_ZERO,
      .DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA,
      .BlendOpAlpha = D3D11_BLEND_OP_ADD,
      .RenderTargetWriteMask = static_cast<UINT8>(D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_ALPHA),
  };
  const D3D11_RENDER_TARGET_BLEND_DESC blend_albedo = {
      .BlendEnable = TRUE,
      .SrcBlend = D3D11_BLEND_ZERO,
      .DestBlend = D3D11_BLEND_INV_SRC_ALPHA,
      .BlendOp = D3D11_BLEND_OP_ADD,
      .SrcBlendAlpha = D3D11_BLEND_ZERO,
      .DestBlendAlpha = D3D11_BLEND_ONE,
      .BlendOpAlpha = D3D11_BLEND_OP_ADD,
      .RenderTargetWriteMask = COLOR,
  };
  const D3D11_BLEND_DESC blend = {
      .IndependentBlendEnable = TRUE,
      .RenderTarget = {blend_normal, blend_material, blend_albedo, blend_normal},
  };
  native->CreateBlendState(&blend, &state.blend);

  D3D11_RENDER_TARGET_BLEND_DESC blend_snow_clear_alpha = blend_normal;
  blend_snow_clear_alpha.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;  // wetness, emissive
  blend_snow_clear_alpha.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
  const D3D11_BLEND_DESC snow_blend = {
      .IndependentBlendEnable = TRUE,
      .RenderTarget = {blend_normal, blend_snow_clear_alpha, blend_normal, blend_snow_clear_alpha},
  };
  native->CreateBlendState(&snow_blend, &state.snow_blend);
}

inline void OnDestroyDevice(reshade::api::device* device) {
  if (device != state.device) return;
  ReleaseTextures(device);
  for (const auto pipeline : {state.cover_pass, state.ground_pass, state.measure_pass, state.flatness_pass,
                              state.mask_pass, state.water_pass, state.snow_roofs_pass, state.snow_pass}) {
    if (pipeline.handle != 0u) {
      device->destroy_pipeline(pipeline);
    }
  }
  state = {};
}

inline void Use(DWORD fdw_reason, ShaderInjectData* data) {
  switch (fdw_reason) {
    case DLL_PROCESS_ATTACH:
      injection = data;
      reshade::register_event<reshade::addon_event::init_device>(OnInitDevice);
      reshade::register_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      reshade::register_event<reshade::addon_event::destroy_swapchain>(OnDestroySwapchain);
      reshade::register_event<reshade::addon_event::draw_indexed>(OnDrawIndexed);
      reshade::register_event<reshade::addon_event::present>(OnPresent);
      break;
    case DLL_PROCESS_DETACH:
      reshade::unregister_event<reshade::addon_event::init_device>(OnInitDevice);
      reshade::unregister_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      reshade::unregister_event<reshade::addon_event::destroy_swapchain>(OnDestroySwapchain);
      reshade::unregister_event<reshade::addon_event::draw_indexed>(OnDrawIndexed);
      reshade::unregister_event<reshade::addon_event::present>(OnPresent);
      break;
  }
}

}  // namespace puddles
