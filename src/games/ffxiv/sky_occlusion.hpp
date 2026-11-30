/*
 * Sky occlusion (large scale AO) for FFXIV.
 *
 * The game draws its sun shadows into one depth atlas, the cascades stacked vertically
 * (max settings: 5 x 2048x2048 in 2048x10240). The casters take their projection from
 * g_CameraParameter.m_MainViewToProjectionMatrix (b0 or b1 depending on the vertex shader, its
 * constant buffer is the only bound one with 944 bytes); a new camera buffer per cascade is all
 * that changes between cascades.
 *
 * Every caster draw of every cascade is issued a second time into the mod's 1024x1024 height
 * map: own depth target, viewport, rasterizer (no culling, no bias) and depth state, and a copy
 * of the camera constants with an orthographic top down projection around the camera
 * (sky_occlusion_build). The depth test keeps the highest occluder per texel. The game's vertex
 * and pixel shaders (alpha test) are reused, so foliage, wind and skinning match the shadows.
 *
 * Behind the game's AO main pass the sky pass (sky_occlusion) searches the height map for the
 * horizon around every pixel; the full res AO temporal pass multiplies the result in. Needs the
 * full res AO (GT-VBAO Full or CORTAO) and the game's sun shadows.
 *
 * The replay uses the native D3D11 context: the mod's own calls don't raise ReShade events, so
 * every state it changes is saved and restored around each draw.
 */

#pragma once

#include <d3d11.h>

#include <array>
#include <cstdint>
#include <initializer_list>

#include <include/reshade.hpp>

#include "./ao_full.hpp"
#include "./shared.h"

namespace sky_occlusion {

inline constexpr uint32_t kHeightMapSize = 1024u;             // SKY_HEIGHT_MAP_SIZE
inline constexpr uint32_t kCameraParameterSize = 944u;        // g_CameraParameter (shader reflection)
inline constexpr uint32_t kSkyCameraRegisters = 60u;          // SKY_CAMERA_REGISTERS: + c59 parameters
inline constexpr uint32_t kSkyCameraSlot = 2u;                // sky pass b2
inline constexpr uint32_t kHeightMapSlot = 28u;               // sky pass t28
inline constexpr uint32_t kVertexConstantSlotsSearched = 4u;  // casters bind the camera at b0 or b1

struct State {
  reshade::api::pipeline build = {0u};
  reshade::api::pipeline sky = {0u};

  reshade::api::resource height_map = {0u};
  reshade::api::resource_view height_map_dsv = {0u};
  reshade::api::resource_view height_map_srv = {0u};
  reshade::api::resource sky_camera_raw = {0u};  // written by the build pass
  reshade::api::resource_view sky_camera_uav = {0u};
  reshade::api::resource sky_camera = {0u};      // constant buffer copy of sky_camera_raw
  ID3D11RasterizerState* rasterizer = nullptr;
  ID3D11DepthStencilState* depth_stencil = nullptr;

  ao_full::Texture result;

  // Per frame.
  bool atlas_bound = false;   // the bound depth target is a cascade atlas (taller than wide)
  uint32_t atlas_width = 0u;
  bool in_cascade = false;    // ... and the viewport is one of its cascades
  bool height_map_ready = false;
  bool missing_camera_logged = false;
};

inline State state;
inline ShaderInjectData* injection = nullptr;

inline bool Enabled() {
  return injection != nullptr && injection->custom_sky_occlusion > 0.f && ao_full::Enabled();
}

// ----------------------------------------------------------------------------------------------
// Resources

inline void OnInitDevice(reshade::api::device* device) {
  if (device->get_api() != reshade::api::device_api::d3d11) return;
  state.build = ao_full::CreateComputePipeline(device, __sky_occlusion_build);
  state.sky = ao_full::CreateComputePipeline(device, __sky_occlusion);

  if (device->create_resource(
          reshade::api::resource_desc(kHeightMapSize, kHeightMapSize, 1, 1, reshade::api::format::r32_typeless, 1,
                                      reshade::api::memory_heap::gpu_only,
                                      reshade::api::resource_usage::depth_stencil | reshade::api::resource_usage::shader_resource),
          nullptr, reshade::api::resource_usage::shader_resource, &state.height_map)) {
    device->create_resource_view(state.height_map, reshade::api::resource_usage::depth_stencil,
                                 reshade::api::resource_view_desc(reshade::api::format::d32_float), &state.height_map_dsv);
    device->create_resource_view(state.height_map, reshade::api::resource_usage::shader_resource,
                                 reshade::api::resource_view_desc(reshade::api::format::r32_float), &state.height_map_srv);
  }

  const uint64_t sky_camera_size = kSkyCameraRegisters * 16u;
  if (device->create_resource(
          reshade::api::resource_desc(sky_camera_size, reshade::api::memory_heap::gpu_only,
                                      reshade::api::resource_usage::unordered_access | reshade::api::resource_usage::copy_source),
          nullptr, reshade::api::resource_usage::unordered_access, &state.sky_camera_raw)) {
    device->create_resource_view(
        state.sky_camera_raw, reshade::api::resource_usage::unordered_access,
        reshade::api::resource_view_desc(reshade::api::resource_view_type::buffer, reshade::api::format::r32g32b32a32_float,
                                         0u, kSkyCameraRegisters),
        &state.sky_camera_uav);
  }
  device->create_resource(
      reshade::api::resource_desc(sky_camera_size, reshade::api::memory_heap::gpu_only,
                                  reshade::api::resource_usage::constant_buffer | reshade::api::resource_usage::copy_dest),
      nullptr, reshade::api::resource_usage::constant_buffer, &state.sky_camera);

  auto* native_device = reinterpret_cast<ID3D11Device*>(device->get_native());
  const D3D11_RASTERIZER_DESC rasterizer_desc = {
      .FillMode = D3D11_FILL_SOLID,
      .CullMode = D3D11_CULL_NONE,
      .FrontCounterClockwise = FALSE,
      .DepthBias = 0,
      .DepthBiasClamp = 0.f,
      .SlopeScaledDepthBias = 0.f,
      .DepthClipEnable = TRUE,
      .ScissorEnable = FALSE,
      .MultisampleEnable = FALSE,
      .AntialiasedLineEnable = FALSE,
  };
  native_device->CreateRasterizerState(&rasterizer_desc, &state.rasterizer);
  D3D11_DEPTH_STENCIL_DESC depth_stencil_desc = {};
  depth_stencil_desc.DepthEnable = TRUE;
  depth_stencil_desc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
  depth_stencil_desc.DepthFunc = D3D11_COMPARISON_LESS;
  native_device->CreateDepthStencilState(&depth_stencil_desc, &state.depth_stencil);
}

inline void OnDestroyDevice(reshade::api::device* device) {
  if (device->get_api() != reshade::api::device_api::d3d11) return;
  ao_full::DestroyTexture(device, state.result);
  for (auto view : {state.height_map_dsv, state.height_map_srv, state.sky_camera_uav}) {
    if (view.handle != 0u) device->destroy_resource_view(view);
  }
  for (auto resource : {state.height_map, state.sky_camera_raw, state.sky_camera}) {
    if (resource.handle != 0u) device->destroy_resource(resource);
  }
  for (auto pipeline : {state.build, state.sky}) {
    if (pipeline.handle != 0u) device->destroy_pipeline(pipeline);
  }
  if (state.rasterizer != nullptr) state.rasterizer->Release();
  if (state.depth_stencil != nullptr) state.depth_stencil->Release();
  state = {};
}

inline bool ResourcesReady() {
  return state.build.handle != 0u && state.sky.handle != 0u
         && state.height_map_dsv.handle != 0u && state.height_map_srv.handle != 0u
         && state.sky_camera_uav.handle != 0u && state.sky_camera.handle != 0u
         && state.rasterizer != nullptr && state.depth_stencil != nullptr
         && ao_full::state.constants_layout.handle != 0u;
}

// ----------------------------------------------------------------------------------------------
// Height map

// The cascade atlas is the depth target that is a vertical strip of square cascades.
inline void OnBindRenderTargets(reshade::api::command_list* cmd_list, uint32_t, const reshade::api::resource_view*,
                                reshade::api::resource_view dsv) {
  state.atlas_bound = false;
  state.in_cascade = false;
  if (!Enabled() || dsv.handle == 0u) return;
  auto* device = cmd_list->get_device();
  auto resource = device->get_resource_from_view(dsv);
  if (resource.handle == 0u) return;
  auto desc = device->get_resource_desc(resource);
  if (desc.type != reshade::api::resource_type::texture_2d) return;
  const uint32_t width = desc.texture.width;
  const uint32_t height = desc.texture.height;
  state.atlas_bound = width != 0u && height > width && height % width == 0u;
  state.atlas_width = width;
}

inline void OnBindViewports(reshade::api::command_list*, uint32_t first, uint32_t count,
                            const reshade::api::viewport* viewports) {
  state.in_cascade = state.atlas_bound && first == 0u && count >= 1u
                     && viewports[0].width == static_cast<float>(state.atlas_width)
                     && viewports[0].height == static_cast<float>(state.atlas_width);
}

// Issues the current caster draw again into the height map. `draw` repeats the game's call.
template <typename Draw>
void Replay(reshade::api::command_list* cmd_list, const Draw& draw) {
  if (!state.in_cascade || !Enabled() || !ResourcesReady()) return;
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());

  std::array<ID3D11Buffer*, kVertexConstantSlotsSearched> vertex_constants = {};
  context->VSGetConstantBuffers(0u, kVertexConstantSlotsSearched, vertex_constants.data());
  uint32_t camera_slot = kVertexConstantSlotsSearched;
  for (uint32_t slot = 0; slot < kVertexConstantSlotsSearched; ++slot) {
    if (vertex_constants[slot] == nullptr) continue;
    D3D11_BUFFER_DESC desc;
    vertex_constants[slot]->GetDesc(&desc);
    if (desc.ByteWidth == kCameraParameterSize) {
      camera_slot = slot;
      break;
    }
  }

  if (camera_slot < kVertexConstantSlotsSearched) {
    if (!state.height_map_ready) {
      // First caster of the frame: the build pass turns its camera constants (at compute b0)
      // into the sky camera. Compute shader, b0 and u0 are the game's again afterwards.
      ID3D11ComputeShader* saved_shader = nullptr;
      context->CSGetShader(&saved_shader, nullptr, nullptr);
      ID3D11Buffer* saved_constants = nullptr;
      context->CSGetConstantBuffers(0u, 1u, &saved_constants);
      ID3D11UnorderedAccessView* saved_uav = nullptr;
      context->CSGetUnorderedAccessViews(0u, 1u, &saved_uav);

      context->CSSetConstantBuffers(0u, 1u, &vertex_constants[camera_slot]);
      ao_full::PushUavs(cmd_list, 0, {state.sky_camera_uav});
      ao_full::Dispatch(cmd_list, state.build, kSkyCameraRegisters, 1u, 64u);
      ao_full::PushUavs(cmd_list, 0, {{0u}});
      cmd_list->copy_buffer_region(state.sky_camera_raw, 0u, state.sky_camera, 0u, UINT64_MAX);

      context->CSSetShader(saved_shader, nullptr, 0u);
      context->CSSetConstantBuffers(0u, 1u, &saved_constants);
      const UINT keep_counter = static_cast<UINT>(-1);
      context->CSSetUnorderedAccessViews(0u, 1u, &saved_uav, &keep_counter);
      if (saved_shader != nullptr) saved_shader->Release();
      if (saved_constants != nullptr) saved_constants->Release();
      if (saved_uav != nullptr) saved_uav->Release();

      const float clear_depth = 1.f;
      cmd_list->clear_depth_stencil_view(state.height_map_dsv, &clear_depth, nullptr, 0, nullptr);
      state.height_map_ready = true;
    }

    std::array<ID3D11RenderTargetView*, D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT> saved_targets = {};
    ID3D11DepthStencilView* saved_depth = nullptr;
    context->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, saved_targets.data(), &saved_depth);
    ID3D11DepthStencilState* saved_depth_stencil = nullptr;
    UINT saved_stencil_ref = 0u;
    context->OMGetDepthStencilState(&saved_depth_stencil, &saved_stencil_ref);
    ID3D11RasterizerState* saved_rasterizer = nullptr;
    context->RSGetState(&saved_rasterizer);
    std::array<D3D11_VIEWPORT, D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE> saved_viewports = {};
    UINT saved_viewport_count = static_cast<UINT>(saved_viewports.size());
    context->RSGetViewports(&saved_viewport_count, saved_viewports.data());

    auto* height_map_dsv = reinterpret_cast<ID3D11DepthStencilView*>(state.height_map_dsv.handle);
    auto* sky_camera = reinterpret_cast<ID3D11Buffer*>(state.sky_camera.handle);
    const D3D11_VIEWPORT viewport = {
        .TopLeftX = 0.f,
        .TopLeftY = 0.f,
        .Width = static_cast<float>(kHeightMapSize),
        .Height = static_cast<float>(kHeightMapSize),
        .MinDepth = 0.f,
        .MaxDepth = 1.f,
    };
    context->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, height_map_dsv, 0u,
                                                       D3D11_KEEP_UNORDERED_ACCESS_VIEWS, nullptr, nullptr);
    context->OMSetDepthStencilState(state.depth_stencil, 0u);
    context->RSSetState(state.rasterizer);
    context->RSSetViewports(1u, &viewport);
    context->VSSetConstantBuffers(camera_slot, 1u, &sky_camera);

    draw();

    context->VSSetConstantBuffers(camera_slot, 1u, &vertex_constants[camera_slot]);
    context->RSSetViewports(saved_viewport_count, saved_viewports.data());
    context->RSSetState(saved_rasterizer);
    context->OMSetDepthStencilState(saved_depth_stencil, saved_stencil_ref);
    context->OMSetRenderTargetsAndUnorderedAccessViews(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, saved_targets.data(),
                                                       saved_depth, 0u, D3D11_KEEP_UNORDERED_ACCESS_VIEWS,
                                                       nullptr, nullptr);
    for (auto* target : saved_targets) {
      if (target != nullptr) target->Release();
    }
    if (saved_depth != nullptr) saved_depth->Release();
    if (saved_depth_stencil != nullptr) saved_depth_stencil->Release();
    if (saved_rasterizer != nullptr) saved_rasterizer->Release();
  } else if (!state.missing_camera_logged) {
    state.missing_camera_logged = true;
    reshade::log::message(reshade::log::level::warning,
                          "ffxiv: sky occlusion: no 944 byte camera constant buffer bound at a cascade draw");
  }

  for (auto* buffer : vertex_constants) {
    if (buffer != nullptr) buffer->Release();
  }
}

inline bool OnDraw(reshade::api::command_list* cmd_list, uint32_t vertex_count, uint32_t instance_count,
                   uint32_t first_vertex, uint32_t first_instance) {
  Replay(cmd_list, [&]() { cmd_list->draw(vertex_count, instance_count, first_vertex, first_instance); });
  return false;
}

inline bool OnDrawIndexed(reshade::api::command_list* cmd_list, uint32_t index_count, uint32_t instance_count,
                          uint32_t first_index, int32_t vertex_offset, uint32_t first_instance) {
  Replay(cmd_list, [&]() { cmd_list->draw_indexed(index_count, instance_count, first_index, vertex_offset, first_instance); });
  return false;
}

// ----------------------------------------------------------------------------------------------
// Sky pass

// Behind the game's AO main pass, after the full res AO's own passes: the game's AO constants
// (b1) are still bound. Hands the result to the full res AO's temporal pass.
inline void OnAoMainPassDrawn(reshade::api::command_list* cmd_list) {
  if (!state.height_map_ready || !Enabled() || !ResourcesReady()) return;
  if (!ao_full::state.spatial_ready || ao_full::state.depth_srv.handle == 0u) return;

  auto* device = cmd_list->get_device();
  const uint32_t width = ao_full::state.width;
  const uint32_t height = ao_full::state.height;
  if (state.result.resource.handle != 0u) {
    auto desc = device->get_resource_desc(state.result.resource);
    if (desc.texture.width != width || desc.texture.height != height) ao_full::DestroyTexture(device, state.result);
  }
  if (state.result.resource.handle == 0u
      && !ao_full::CreateTexture(device, width, height, reshade::api::format::r8_unorm, state.result)) {
    ao_full::DestroyTexture(device, state.result);
    return;
  }

  const auto saved_uavs = ao_full::SaveUavs(cmd_list);
  const reshade::api::buffer_range sky_camera = {state.sky_camera, 0u, UINT64_MAX};
  cmd_list->push_descriptors(
      reshade::api::shader_stage::compute, reshade::api::pipeline_layout{0u}, 0,
      reshade::api::descriptor_table_update{{}, kSkyCameraSlot, 0, 1, reshade::api::descriptor_type::constant_buffer, &sky_camera});
  ao_full::PushSrvs(cmd_list, 20, {ao_full::state.depth_srv});
  ao_full::PushSrvs(cmd_list, kHeightMapSlot, {state.height_map_srv});
  ao_full::PushUavs(cmd_list, 0, {state.result.uav});
  ao_full::Dispatch(cmd_list, state.sky);
  ao_full::PushUavs(cmd_list, 0, {{0u}});
  ao_full::PushSrvs(cmd_list, kHeightMapSlot, {{0u}});
  ao_full::PushSrvs(cmd_list, 20, {{0u}});
  const reshade::api::buffer_range no_buffer = {};
  cmd_list->push_descriptors(
      reshade::api::shader_stage::compute, reshade::api::pipeline_layout{0u}, 0,
      reshade::api::descriptor_table_update{{}, kSkyCameraSlot, 0, 1, reshade::api::descriptor_type::constant_buffer, &no_buffer});
  ao_full::RestoreUavs(cmd_list, saved_uavs);

  ao_full::state.sky_occlusion = state.result.srv;
}

inline void OnPresent(reshade::api::command_queue*, reshade::api::swapchain*, const reshade::api::rect*,
                      const reshade::api::rect*, uint32_t, const reshade::api::rect*) {
  state.height_map_ready = false;
  state.atlas_bound = false;
  state.in_cascade = false;
}

inline void Use(DWORD fdw_reason, ShaderInjectData* data) {
  switch (fdw_reason) {
    case DLL_PROCESS_ATTACH:
      injection = data;
      reshade::register_event<reshade::addon_event::init_device>(OnInitDevice);
      reshade::register_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      reshade::register_event<reshade::addon_event::bind_render_targets_and_depth_stencil>(OnBindRenderTargets);
      reshade::register_event<reshade::addon_event::bind_viewports>(OnBindViewports);
      reshade::register_event<reshade::addon_event::draw>(OnDraw);
      reshade::register_event<reshade::addon_event::draw_indexed>(OnDrawIndexed);
      reshade::register_event<reshade::addon_event::present>(OnPresent);
      break;
    case DLL_PROCESS_DETACH:
      reshade::unregister_event<reshade::addon_event::init_device>(OnInitDevice);
      reshade::unregister_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      reshade::unregister_event<reshade::addon_event::bind_render_targets_and_depth_stencil>(OnBindRenderTargets);
      reshade::unregister_event<reshade::addon_event::bind_viewports>(OnBindViewports);
      reshade::unregister_event<reshade::addon_event::draw>(OnDraw);
      reshade::unregister_event<reshade::addon_event::draw_indexed>(OnDrawIndexed);
      reshade::unregister_event<reshade::addon_event::present>(OnPresent);
      break;
  }
}

}  // namespace sky_occlusion
