/*
 * Sky occlusion (large scale AO) for FFXIV.
 *
 * The game draws its sun shadows into one depth atlas, the cascades stacked vertically
 * (max settings: 5 x 2048x2048 in 2048x10240). The casters take their projection from
 * g_CameraParameter.m_MainViewToProjectionMatrix (b0 or b1 depending on the vertex shader); a new
 * camera buffer per cascade is all that changes between cascades. Its slot is read from each
 * vertex shader's reflection when the game creates it (the D3D11 buffer is 1024 bytes, larger
 * than the struct, so its size doesn't identify it).
 *
 * At the first draw of each cascade its camera constants are copied into the mod's buffer (one
 * small copy per cascade, nothing else happens during the shadow pass). Behind the game's AO main
 * pass, when the cascades are complete, before the full res AO's passes:
 *   - sky_occlusion_build: cascade clip -> camera relative sky space matrices, placement of the
 *     two height maps (2048x2048 each, near: +-128 m, far: the whole range),
 *   - sky_occlusion_scatter: every cascade texel is the first surface the sun hits; reprojected
 *     into the height maps they keep the highest per texel (InterlockedMax), read as 2x2 gathers; blocks of the fine
 *     near cascades write only their highest point (reduced in group shared memory), casters deep
 *     inside the near map skip the far map (never read there), tiles outside the far map load nothing,
 *   - sky_occlusion_downsample: max filtered mips 1-5 in one pass per map (far samples, gaps of the
 *     coarse cascades); the far map is skipped while the range keeps it the near map's size,
 *   - per pixel horizon search at half resolution: for GT-VBAO and Vanilla a visibility (sky_occlusion) the
 *     full res AO temporal pass multiplies in; for CORTAO the horizons in 8 directions
 *     (sky_occlusion_horizons) its main pass tests its rays against (one bit mask for both).
 * All of this runs before the full res AO's own passes.
 * On request (button in the menu) the cascades' extent is logged, read back a few frames later
 * (no stall): the game's shadow distance is the useful limit of the range.
 * Needs the full res AO (Vanilla Full, GT-VBAO Full or CORTAO) and sun shadows (no effect where the game draws
 * no casters into the cascades: caves, dense forests).
 */

#pragma once

#include <d3d11.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <cstring>
#include <initializer_list>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <include/reshade.hpp>

#include "../../../utils/data.hpp"
#include "./ao_full.hpp"
#include "../core/compute_backup.hpp"
#include "../ui/performance.hpp"
#include "../shared.h"

namespace sky_occlusion {

inline constexpr uint32_t kHeightMapSize = 2048u;  // SKY_HEIGHT_MAP_SIZE (mips: ao_full::kPyramidMips)
inline constexpr uint32_t kSkyDataCascades = 8u;   // SKY_DATA_CASCADES
inline constexpr uint32_t kReadbackFrames = 3u;    // frames between the copy and the map
inline constexpr uint32_t kMaxMapAge = 8u;         // presents (other windows count too), see HeightMapReady
inline constexpr uint32_t kMaxCascades = 8u;       // SKY_MAX_CASCADES
inline constexpr uint32_t kSkyDataSize = 8u + (4u * kMaxCascades);  // float4, see sky_occlusion_common.hlsli
inline constexpr uint32_t kCascadeCameraBytes = 1024u;  // 64 registers per cascade in the copy
inline constexpr uint32_t kCameraCopyBytes = 944u;      // g_CameraParameter (shader reflection)
// m_MainViewToProjectionMatrix rows c22-c24 (MAIN_VIEW_TO_PROJECTION in sky_occlusion_build): zeroed
// for cascades not captured this frame, so the build pass writes no matrix for them.
inline constexpr uint32_t kCameraProjectionOffset = 22u * 16u;
inline constexpr uint32_t kCameraProjectionBytes = 3u * 16u;
inline constexpr std::string_view kCameraParameterName = "g_CameraParameter";

struct State {
  reshade::api::device* device = nullptr;  // owner of the pipelines, see ao_full::State
  reshade::api::pipeline build = {0u};
  reshade::api::pipeline scatter = {0u};
  reshade::api::pipeline downsample = {0u};
  reshade::api::pipeline sky = {0u};
  reshade::api::pipeline horizons = {0u};

  // Camera constants of each cascade (copied from the game's buffers) and the sky data.
  reshade::api::resource cascade_cameras = {0u};
  reshade::api::resource_view cascade_cameras_srv = {0u};
  reshade::api::resource sky_data = {0u};
  reshade::api::resource_view sky_data_srv = {0u};
  reshade::api::resource_view sky_data_uav = {0u};

  reshade::api::resource sky_data_readback = {0u};  // cascade extents, logged on request
  reshade::api::resource zero_rows = {0u};          // kCameraProjectionBytes of zeros
  reshade::api::sampler gather_sampler = {0u};      // the scatter's gathers (s15)


  // Created while the sky occlusion is enabled (OnPresent), about 43 MB together.
  ao_full::Pyramid near_map;  // r32_uint, EncodeSkyHeight
  ao_full::Pyramid far_map;
  ao_full::Texture result;    // half resolution: r8_unorm visibility (GT-VBAO), r32g32_uint horizons (CORTAO)

  uint32_t map_age = kMaxMapAge;  // presents since the height maps were built

  // The game's cascade atlas and the mod's view of it.
  reshade::api::resource atlas = {0u};
  reshade::api::resource_view atlas_srv = {0u};

  // Per frame.
  reshade::api::resource bound_atlas = {0u};  // the bound depth target is a cascade atlas
  uint32_t atlas_width = 0u;
  uint32_t cascade = kMaxCascades;  // cascade of the bound viewport, kMaxCascades: none
  uint32_t captured_cascades = 0u;  // bit mask
  bool camera_logged = false;
  uint32_t readback_frames = 0u;    // frames since the sky data was copied for the log, 0: none
  bool log_requested = false;       // set by the menu button, done at the next sky pass
};

inline State state;
inline ShaderInjectData* injection = nullptr;

// Vertex shaders that declare g_CameraParameter -> its constant buffer slot. Keyed by the D3D11
// pipeline handle, which is the native ID3D11VertexShader*. Filled on the game's loader threads.
inline renodx::utils::data::ParallelFlatHashMap<uint64_t, uint32_t, std::shared_mutex> camera_slots;

inline bool point_light_pack_loaded = false;

// Local point light wrappers read the sky-free AO channel (.y); without renodx\ffxiv-point-lights.pak
// the game's vanilla local lights read .x and would be darkened by sky occlusion.
inline bool Enabled() {
  return injection != nullptr && injection->custom_sky_occlusion > 0.f && ao_full::Enabled()
         && point_light_pack_loaded;
}

// ----------------------------------------------------------------------------------------------
// Resources

inline void ForgetAtlas(reshade::api::device* device) {
  if (state.atlas_srv.handle != 0u) {
    device->destroy_resource_view(state.atlas_srv);
  }
  state.atlas_srv = {0u};
  state.atlas = {0u};
}

inline void OnInitDevice(reshade::api::device* device) {
  if (device->get_api() != reshade::api::device_api::d3d11 || state.device != nullptr) return;
  state.device = device;
  state.build = ao_full::CreateComputePipeline(device, __sky_occlusion_build);
  state.scatter = ao_full::CreateComputePipeline(device, __sky_occlusion_scatter);
  state.downsample = ao_full::CreateComputePipeline(device, __sky_occlusion_downsample);
  state.sky = ao_full::CreateComputePipeline(device, __sky_occlusion);
  state.horizons = ao_full::CreateComputePipeline(device, __sky_occlusion_horizons);

  const auto float4_format = reshade::api::format::r32g32b32a32_float;
  if (device->create_resource(
          reshade::api::resource_desc(kMaxCascades * kCascadeCameraBytes, reshade::api::memory_heap::gpu_only,
                                      reshade::api::resource_usage::shader_resource | reshade::api::resource_usage::copy_dest),
          nullptr, reshade::api::resource_usage::shader_resource, &state.cascade_cameras)) {
    device->create_resource_view(
        state.cascade_cameras, reshade::api::resource_usage::shader_resource,
        reshade::api::resource_view_desc(reshade::api::resource_view_type::buffer, float4_format, 0u,
                                         kMaxCascades * kCascadeCameraBytes / 16u),
        &state.cascade_cameras_srv);
  }
  if (device->create_resource(
          reshade::api::resource_desc(kSkyDataSize * 16u, reshade::api::memory_heap::gpu_only,
                                      reshade::api::resource_usage::shader_resource | reshade::api::resource_usage::unordered_access),
          nullptr, reshade::api::resource_usage::shader_resource, &state.sky_data)) {
    const auto view_desc = reshade::api::resource_view_desc(reshade::api::resource_view_type::buffer, float4_format, 0u, kSkyDataSize);
    device->create_resource_view(state.sky_data, reshade::api::resource_usage::shader_resource, view_desc, &state.sky_data_srv);
    device->create_resource_view(state.sky_data, reshade::api::resource_usage::unordered_access, view_desc, &state.sky_data_uav);
  }
  device->create_resource(
      reshade::api::resource_desc(kSkyDataSize * 16u, reshade::api::memory_heap::gpu_to_cpu,
                                  reshade::api::resource_usage::copy_dest),
      nullptr, reshade::api::resource_usage::copy_dest, &state.sky_data_readback);
  uint8_t zeros[kCameraProjectionBytes] = {};
  const reshade::api::subresource_data zero_data = {.data = zeros};
  device->create_resource(
      reshade::api::resource_desc(kCameraProjectionBytes, reshade::api::memory_heap::gpu_only,
                                  reshade::api::resource_usage::copy_source),
      &zero_data, reshade::api::resource_usage::copy_source, &state.zero_rows);
  device->create_sampler(reshade::api::sampler_desc{}, &state.gather_sampler);
}

inline void DestroyHeightMaps(reshade::api::device* device) {
  ao_full::DestroyPyramid(device, state.near_map);
  ao_full::DestroyPyramid(device, state.far_map);
  state.map_age = kMaxMapAge;
}

inline void OnDestroyDevice(reshade::api::device* device) {
  if (device != state.device) return;
  ForgetAtlas(device);
  DestroyHeightMaps(device);
  ao_full::DestroyTexture(device, state.result);
  for (auto view : {state.cascade_cameras_srv, state.sky_data_srv, state.sky_data_uav}) {
    if (view.handle != 0u) {
      device->destroy_resource_view(view);
    }
  }
  for (auto resource : {state.cascade_cameras, state.sky_data, state.sky_data_readback, state.zero_rows}) {
    if (resource.handle != 0u) {
      device->destroy_resource(resource);
    }
  }
  for (auto pipeline : {state.build, state.scatter, state.downsample, state.sky, state.horizons}) {
    if (pipeline.handle != 0u) {
      device->destroy_pipeline(pipeline);
    }
  }
  if (state.gather_sampler.handle != 0u) device->destroy_sampler(state.gather_sampler);
  state = {};
}

// Whether the near map and the sky data hold a height map of the last frames (puddles.hpp reads them
// before this frame's are built).
inline bool HeightMapReady() {
  return state.near_map.srv.handle != 0u && state.map_age < kMaxMapAge;
}

inline bool ResourcesReady() {
  return state.build.handle != 0u && state.scatter.handle != 0u && state.downsample.handle != 0u
         && state.sky.handle != 0u && state.horizons.handle != 0u && state.cascade_cameras_srv.handle != 0u
         && state.sky_data_srv.handle != 0u && state.sky_data_uav.handle != 0u && state.zero_rows.handle != 0u
         && state.gather_sampler.handle != 0u && state.near_map.resource.handle != 0u && state.far_map.resource.handle != 0u
         && ao_full::state.constants_layout.handle != 0u;
}

// Reads the bind point of g_CameraParameter from the vertex shader's DXBC reflection (RDEF chunk).
inline void OnInitPipeline(reshade::api::device* device, reshade::api::pipeline_layout, uint32_t subobject_count,
                           const reshade::api::pipeline_subobject* subobjects, reshade::api::pipeline pipeline) {
  if (device->get_api() != reshade::api::device_api::d3d11) return;
  for (uint32_t i = 0; i < subobject_count; ++i) {
    if (subobjects[i].type != reshade::api::pipeline_subobject_type::vertex_shader || subobjects[i].data == nullptr) continue;
    const auto* desc = static_cast<const reshade::api::shader_desc*>(subobjects[i].data);
    const auto* code = static_cast<const uint8_t*>(desc->code);
    const size_t size = desc->code_size;
    auto read = [&](size_t offset) {
      uint32_t value = 0u;
      if (offset + sizeof(value) <= size) {
        std::memcpy(&value, code + offset, sizeof(value));
      }
      return value;
    };
    // Container: "DXBC", 16 byte checksum, version, total size, chunk count, chunk offsets.
    if (code == nullptr || size < 32u || std::memcmp(code, "DXBC", 4) != 0) continue;
    const uint32_t chunk_count = read(28u);
    for (uint32_t chunk = 0; chunk < chunk_count; ++chunk) {
      const size_t chunk_offset = read(32u + (chunk * 4u));
      if (chunk_offset + 8u > size || std::memcmp(code + chunk_offset, "RDEF", 4) != 0) continue;
      // RDEF: cbuffer count/offset, binding count/offset; a binding is 8 uint32: name offset, type
      // (0 = cbuffer), return type, dimension, samples, bind point, bind count, flags.
      const size_t base = chunk_offset + 8u;
      const uint32_t binding_count = read(base + 8u);
      const size_t bindings = base + read(base + 12u);
      for (uint32_t binding = 0; binding < binding_count; ++binding) {
        const size_t entry = bindings + (binding * 32u);
        if (entry + 32u > size || read(entry + 4u) != 0u) continue;
        const size_t name = base + read(entry);
        if (name + kCameraParameterName.size() + 1u > size) continue;
        if (std::memcmp(code + name, kCameraParameterName.data(), kCameraParameterName.size()) != 0
            || code[name + kCameraParameterName.size()] != 0u) {
          continue;
        }
        camera_slots.insert_or_assign(pipeline.handle, read(entry + 20u));
        return;
      }
    }
  }
}

inline void OnDestroyPipeline(reshade::api::device*, reshade::api::pipeline pipeline) {
  camera_slots.erase(pipeline.handle);
}

// ----------------------------------------------------------------------------------------------
// Shadow pass: cascade cameras

// A depth only target that is taller than wide but no cascade strip the mod can use: logged once
// per size (how a shadow plugin's atlas shows up when Sky Occlusion stays off).
inline void LogRejectedAtlas(uint32_t width, uint32_t height) {
  static std::vector<std::pair<uint32_t, uint32_t>> logged;
  static std::mutex mutex;
  if (width == 0u || height <= width) return;
  const std::scoped_lock lock(mutex);
  const auto size = std::make_pair(width, height);
  if (std::ranges::find(logged, size) != logged.end() || logged.size() >= 8u) return;
  logged.push_back(size);
  const std::string message = "ffxiv: sky occlusion: depth target " + std::to_string(width) + "x"
                              + std::to_string(height) + " is no cascade atlas (needs an even width and square cascades)";
  reshade::log::message(reshade::log::level::info, message.c_str());
}

// The cascade atlas is the depth target that is a vertical strip of square cascades.
inline void OnBindRenderTargets(reshade::api::command_list* cmd_list, uint32_t count, const reshade::api::resource_view* rtvs,
                                reshade::api::resource_view dsv) {
  state.bound_atlas = {0u};
  state.cascade = kMaxCascades;
  if (!Enabled() || dsv.handle == 0u) return;
  // The sun shadow pass is depth only.
  if (std::any_of(rtvs, rtvs + count, [](const reshade::api::resource_view& rtv) { return rtv.handle != 0u; })) return;
  auto* device = cmd_list->get_device();
  auto resource = device->get_resource_from_view(dsv);
  if (resource.handle == 0u) return;
  auto desc = device->get_resource_desc(resource);
  if (desc.type != reshade::api::resource_type::texture_2d) return;
  const uint32_t width = desc.texture.width;
  const uint32_t height = desc.texture.height;
  // Square cascades a multiple of 16 texels wide: the scatter's thread groups (16x16 texels) then
  // never straddle two cascades.
  // Even width: a thread's 2x2 gather stays in one cascade (the scatter lays its groups out per
  // cascade, so the width needn't be a multiple of its 16 texel groups).
  if (width == 0u || width % 2u != 0u || height <= width || height % width != 0u) {
    LogRejectedAtlas(width, height);
    return;
  }
  state.bound_atlas = resource;
  state.atlas_width = width;
}

inline void OnBindViewports(reshade::api::command_list*, uint32_t first, uint32_t count,
                            const reshade::api::viewport* viewports) {
  state.cascade = kMaxCascades;
  if (state.bound_atlas.handle == 0u || first != 0u || count == 0u) return;
  const auto& viewport = viewports[0];
  const auto width = static_cast<float>(state.atlas_width);
  if (viewport.width != width || viewport.height != width || viewport.y < 0.f) return;
  // The game's viewports carry a half pixel offset (y = 0.5, 2048.5, ...).
  state.cascade = std::min(static_cast<uint32_t>(viewport.y / width), kMaxCascades);
}

// At the first draw of each cascade: copies its camera constants (slot from the vertex shader).
inline void OnCascadeDraw(reshade::api::command_list* cmd_list) {
  if (state.cascade >= kMaxCascades || (state.captured_cascades & (1u << state.cascade)) != 0u) return;
  if (!Enabled() || !ResourcesReady()) return;
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());

  ID3D11VertexShader* vertex_shader = nullptr;
  context->VSGetShader(&vertex_shader, nullptr, nullptr);
  uint32_t camera_slot = D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT;
  camera_slots.if_contains(reinterpret_cast<uintptr_t>(vertex_shader), [&](const auto& entry) {
    const auto& [shader, slot] = entry;
    camera_slot = slot;
  });
  if (vertex_shader != nullptr) {
    vertex_shader->Release();
  }
  if (camera_slot >= D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT) return;

  ID3D11Buffer* camera_buffer = nullptr;
  context->VSGetConstantBuffers(camera_slot, 1u, &camera_buffer);
  if (camera_buffer == nullptr) return;
  D3D11_BUFFER_DESC camera_desc;
  camera_buffer->GetDesc(&camera_desc);
  if (!state.camera_logged) {
    state.camera_logged = true;
    const std::string message = "ffxiv: sky occlusion: camera constants at b" + std::to_string(camera_slot)
                                + ", " + std::to_string(camera_desc.ByteWidth) + " bytes";
    reshade::log::message(reshade::log::level::info, message.c_str());
  }
  // One atlas per frame: cascades of another vertical strip target don't mix with the sun's.
  const bool other_atlas = state.captured_cascades != 0u && state.atlas.handle != state.bound_atlas.handle;
  if (camera_desc.ByteWidth >= kCameraCopyBytes && !other_atlas) {
    cmd_list->copy_buffer_region(reshade::api::resource{reinterpret_cast<uintptr_t>(camera_buffer)}, 0u,
                                 state.cascade_cameras, state.cascade * kCascadeCameraBytes, kCameraCopyBytes);
    state.captured_cascades |= 1u << state.cascade;
    if (state.atlas.handle != state.bound_atlas.handle) {
      ForgetAtlas(cmd_list->get_device());
      state.atlas = state.bound_atlas;
    }
  }
  camera_buffer->Release();
}

inline bool OnDraw(reshade::api::command_list* cmd_list, uint32_t, uint32_t, uint32_t, uint32_t) {
  OnCascadeDraw(cmd_list);
  return false;
}

inline bool OnDrawIndexed(reshade::api::command_list* cmd_list, uint32_t, uint32_t, uint32_t, int32_t, uint32_t) {
  OnCascadeDraw(cmd_list);
  return false;
}

// ----------------------------------------------------------------------------------------------
// Height map and sky pass

// Behind the game's AO main pass, before the full res AO's own passes: the game's main camera
// constants (b0) and AO constants (b1) are still bound, the cascades are complete. Hands the
// result to the full res AO (CORTAO's main pass or the temporal pass).
inline void OnAoMainPassDrawn(reshade::api::command_list* cmd_list) {
  if (state.captured_cascades == 0u || state.atlas.handle == 0u || !Enabled() || !ResourcesReady()) return;
  if (!ao_full::PipelinesReady() || ao_full::state.depth_srv.handle == 0u || ao_full::state.normal_srv.handle == 0u
      || ao_full::state.normal_resource.handle == 0u) {
    return;
  }
  auto* device = cmd_list->get_device();
  const bool cortao = ao_full::UseCortao();

  if (state.atlas_srv.handle == 0u) {
    // The atlas' depth format, typeless, read as its depth channel. The default typed format of
    // r16_typeless is r16_float; r24_g8 and r32_g8 already map to their depth channel.
    const auto atlas_format = device->get_resource_desc(state.atlas).texture.format;
    const auto view_format = (atlas_format == reshade::api::format::r16_typeless
                                  ? reshade::api::format::r16_unorm
                                  : reshade::api::format_to_default_typed(atlas_format));
    if (!device->create_resource_view(state.atlas, reshade::api::resource_usage::shader_resource,
                                      reshade::api::resource_view_desc(view_format), &state.atlas_srv)) {
      state.atlas_srv = {0u};
      return;
    }
  }

  // Sized like the full res AO's textures (the G-buffer normals).
  const auto normal_desc = device->get_resource_desc(ao_full::state.normal_resource);
  const uint32_t width = (normal_desc.texture.width + 1u) / 2u;
  const uint32_t height = (normal_desc.texture.height + 1u) / 2u;
  const auto result_format = cortao ? reshade::api::format::r32g32_uint : reshade::api::format::r8_unorm;
  if (state.result.resource.handle != 0u) {
    auto desc = device->get_resource_desc(state.result.resource);
    if (desc.texture.width != width || desc.texture.height != height || desc.texture.format != result_format) {
      ao_full::DestroyTexture(device, state.result);
    }
  }
  if (state.result.resource.handle == 0u
      && !ao_full::CreateTexture(device, width, height, result_format, state.result)) {
    ao_full::DestroyTexture(device, state.result);
    return;
  }

  const ComputeBackup compute_backup(cmd_list);  // the game's bindings back at the end

  // Matrices (main camera at b0, cascade cameras at t21); cascades not captured this frame get
  // zero rows (stale cameras of earlier frames would scatter misplaced casters).
  std::optional<performance::Scope> scope(std::in_place, cmd_list, performance::SKY_BUILD);
  for (uint32_t cascade = 0; cascade < kMaxCascades; ++cascade) {
    if ((state.captured_cascades & (1u << cascade)) == 0u) {
      cmd_list->copy_buffer_region(state.zero_rows, 0u, state.cascade_cameras,
                                   (cascade * kCascadeCameraBytes) + kCameraProjectionOffset, kCameraProjectionBytes);
    }
  }
  ao_full::PushSrvs(cmd_list, 21, {state.cascade_cameras_srv});
  ao_full::PushUavs(cmd_list, 0, {state.sky_data_uav});
  ao_full::Dispatch(cmd_list, state.build, kMaxCascades, 1u, 8u);
  ao_full::PushUavs(cmd_list, 0, {{0u}});
  if (state.log_requested && state.readback_frames == 0u && state.sky_data_readback.handle != 0u) {
    cmd_list->copy_buffer_region(state.sky_data, 0u, state.sky_data_readback, 0u, UINT64_MAX);
    state.readback_frames = 1u;
    state.log_requested = false;
  }

  // Height maps: the cascades scattered into mip 0, then the max mips. With the range at most
  // 120 m the far map covers the same area as the near map and is never read (SkyFarHalfExtent,
  // sky_occlusion_search.hlsli): the scatter skips it, so no clear and no mips either.
  const bool far_map_used = injection->custom_sky_occlusion_range + 8.f > 128.f;
  scope.reset();
  scope.emplace(cmd_list, performance::SKY_SCATTER);
  const uint32_t clear_values[4] = {0u, 0u, 0u, 0u};
  cmd_list->clear_unordered_access_view_uint(state.near_map.mip_uav[0], clear_values);
  if (far_map_used) {
    cmd_list->clear_unordered_access_view_uint(state.far_map.mip_uav[0], clear_values);
  }
  ao_full::PushUavs(cmd_list, 0, {state.near_map.mip_uav[0],
                                  far_map_used ? state.far_map.mip_uav[0] : reshade::api::resource_view{0u}});
  ao_full::PushSrvs(cmd_list, 20, {state.atlas_srv, state.sky_data_srv});
  // s15: a slot the game's compute shaders don't use (bloom binds its own sampler there too).
  cmd_list->push_descriptors(reshade::api::shader_stage::compute, reshade::api::pipeline_layout{0u}, 0,
                             reshade::api::descriptor_table_update{{}, 15u, 0, 1, reshade::api::descriptor_type::sampler,
                                                                   &state.gather_sampler});
  const auto atlas_desc = device->get_resource_desc(state.atlas);
  // One group per 16x16 texels (a 2x2 gather per thread), the rows of groups per cascade (a
  // cascade's last row may be partial).
  const uint32_t atlas_width = atlas_desc.texture.width;
  const uint32_t groups_per_cascade = (atlas_width + 15u) / 16u;
  ao_full::Dispatch(cmd_list, state.scatter, atlas_width,
                    (atlas_desc.texture.height / atlas_width) * groups_per_cascade * 16u, 16u);
  ao_full::PushUavs(cmd_list, 0, {{0u}, {0u}});
  scope.reset();
  scope.emplace(cmd_list, performance::SKY_DOWNSAMPLE);
  // Mips 1-5 in one pass per map (one group per 32x32 texels of mip 0).
  static_assert(ao_full::kPyramidMips == 6u && kHeightMapSize % 32u == 0u, "sky_occlusion_downsample writes mips 1-5");
  for (auto* map : {&state.near_map, &state.far_map}) {
    if (map == &state.far_map && !far_map_used) continue;
    ao_full::PushUavs(cmd_list, 0, {map->mip_uav[1], map->mip_uav[2], map->mip_uav[3], map->mip_uav[4], map->mip_uav[5]});
    ao_full::PushSrvs(cmd_list, 20, {map->mip_srv[0]});
    ao_full::Dispatch(cmd_list, state.downsample, kHeightMapSize, kHeightMapSize, 32u);
  }
  ao_full::PushUavs(cmd_list, 0, {{0u}, {0u}, {0u}, {0u}, {0u}});

  state.map_age = 0u;

  // Sky pass.
  scope.reset();
  scope.emplace(cmd_list, performance::SKY_SEARCH);
  ao_full::PushSrvs(cmd_list, 20, {ao_full::state.depth_srv, ao_full::state.normal_srv});
  ao_full::PushSrvs(cmd_list, 27, {state.sky_data_srv, state.near_map.srv, state.far_map.srv});
  ao_full::PushUavs(cmd_list, 0, {state.result.uav});
  ao_full::Dispatch(cmd_list, cortao ? state.horizons : state.sky, width, height);
  ao_full::PushUavs(cmd_list, 0, {{0u}});
  ao_full::PushSrvs(cmd_list, 27, {{0u}, {0u}, {0u}});
  ao_full::PushSrvs(cmd_list, 20, {{0u}, {0u}});
  scope.reset();

  if (cortao) {
    ao_full::state.sky_horizons = state.result.srv;
    ao_full::state.sky_data = state.sky_data_srv;
  } else {
    ao_full::state.sky_occlusion = state.result.srv;
  }
}

inline void OnPresent(reshade::api::command_queue* queue, reshade::api::swapchain*, const reshade::api::rect*,
                      const reshade::api::rect*, uint32_t, const reshade::api::rect*) {
  auto* device = queue->get_device();
  if (device->get_api() != reshade::api::device_api::d3d11) return;
  if (state.map_age < kMaxMapAge) {
    ++state.map_age;
  }
  // The height maps exist only while the feature is on.
  if (Enabled() && state.near_map.resource.handle == 0u) {
    if (!ao_full::CreatePyramid(device, kHeightMapSize, kHeightMapSize, reshade::api::format::r32_uint, state.near_map)
        || !ao_full::CreatePyramid(device, kHeightMapSize, kHeightMapSize, reshade::api::format::r32_uint, state.far_map)) {
      DestroyHeightMaps(device);
    }
  } else if (!Enabled() && state.near_map.resource.handle != 0u) {
    DestroyHeightMaps(device);
    ao_full::DestroyTexture(device, state.result);
  }

  // Cascade extents in sky space (meters around the camera): a clip unit is half the cascade's
  // width; its center is clip (0, 0).
  if (state.readback_frames != 0u && ++state.readback_frames > kReadbackFrames) {
    state.readback_frames = 0u;
    void* mapped = nullptr;
    if (device->map_buffer_region(state.sky_data_readback, 0u, UINT64_MAX, reshade::api::map_access::read_only, &mapped)
        && mapped != nullptr) {
      const auto* data = static_cast<const float*>(mapped);
      std::string message = "ffxiv: sky occlusion: sun cascades (width, center distance):";
      for (uint32_t cascade = 0; cascade < kMaxCascades; ++cascade) {
        const float* rows = data + ((kSkyDataCascades + (cascade * 4u)) * 4u);
        if (rows[15] != 1.f) continue;
        const float half_width = std::sqrt((rows[0] * rows[0]) + (rows[4] * rows[4]));
        const float center_distance = std::sqrt((rows[3] * rows[3]) + (rows[7] * rows[7]));
        message += " " + std::to_string(cascade + 1u) + ": " + std::to_string(static_cast<int>(2.f * half_width))
                   + " m, " + std::to_string(static_cast<int>(center_distance)) + " m;";
      }
      reshade::log::message(reshade::log::level::info, message.c_str());
      device->unmap_buffer_region(state.sky_data_readback);
    }
  }
  state.captured_cascades = 0u;
  state.bound_atlas = {0u};
  state.cascade = kMaxCascades;
}

inline void OnDestroyResource(reshade::api::device* device, reshade::api::resource resource) {
  if (resource.handle == 0u) return;
  if (resource.handle == state.atlas.handle) {
    ForgetAtlas(device);
  }
  if (resource.handle == state.bound_atlas.handle) {
    state.bound_atlas = {0u};
    state.cascade = kMaxCascades;
  }
}

inline void Use(DWORD fdw_reason, ShaderInjectData* data) {
  switch (fdw_reason) {
    case DLL_PROCESS_ATTACH:
      injection = data;
      reshade::register_event<reshade::addon_event::init_device>(OnInitDevice);
      reshade::register_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      reshade::register_event<reshade::addon_event::init_pipeline>(OnInitPipeline);
      reshade::register_event<reshade::addon_event::destroy_pipeline>(OnDestroyPipeline);
      reshade::register_event<reshade::addon_event::bind_render_targets_and_depth_stencil>(OnBindRenderTargets);
      reshade::register_event<reshade::addon_event::bind_viewports>(OnBindViewports);
      reshade::register_event<reshade::addon_event::draw>(OnDraw);
      reshade::register_event<reshade::addon_event::draw_indexed>(OnDrawIndexed);
      reshade::register_event<reshade::addon_event::present>(OnPresent);
      reshade::register_event<reshade::addon_event::destroy_resource>(OnDestroyResource);
      break;
    case DLL_PROCESS_DETACH:
      reshade::unregister_event<reshade::addon_event::init_device>(OnInitDevice);
      reshade::unregister_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      reshade::unregister_event<reshade::addon_event::init_pipeline>(OnInitPipeline);
      reshade::unregister_event<reshade::addon_event::destroy_pipeline>(OnDestroyPipeline);
      reshade::unregister_event<reshade::addon_event::bind_render_targets_and_depth_stencil>(OnBindRenderTargets);
      reshade::unregister_event<reshade::addon_event::bind_viewports>(OnBindViewports);
      reshade::unregister_event<reshade::addon_event::draw>(OnDraw);
      reshade::unregister_event<reshade::addon_event::draw_indexed>(OnDrawIndexed);
      reshade::unregister_event<reshade::addon_event::present>(OnPresent);
      reshade::unregister_event<reshade::addon_event::destroy_resource>(OnDestroyResource);
      break;
  }
}

}  // namespace sky_occlusion
