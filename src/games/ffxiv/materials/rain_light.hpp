/*
 * Lit rain: the game draws its rain in one fixed color, a drop next to a lantern looks like one in the dark.
 *
 * While it rains or snows, the data of every lamp (g_LightParam, PS b2) is kept at its draw, its form comes from
 * the draw's pixel shader (lighting/lamp_shapes.hpp). Before the first drops or flakes, rain_light (compute) adds
 * the lamps up in a grid in front of the camera, which their pixel shaders read (materials/rain/, materials/snow/,
 * LitRain in rain_cover.hlsli; bound by puddles.hpp with the maps of the roofs).
 *
 * The game maps the same few buffers again before every lamp. It gets memory of the mod to write to instead, which
 * goes into the buffer at the unmap: reading mapped memory back is slow, and copies on the GPU between the lamps'
 * draws made it wait (+0.2 ms at 80 lamps, not seen in the copies' own time).
 */

#pragma once

#include <Windows.h>

#include <d3d11_1.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <utility>
#include <vector>

#include <include/reshade.hpp>

#include <embed/shaders.h>

#include "../../../utils/state.hpp"
#include "../ao/ao_full.hpp"
#include "../core/compute_backup.hpp"
#include "../lighting/lamp_shapes.hpp"
#include "../shared.h"
#include "../ui/performance.hpp"

namespace rain_light {

using Microsoft::WRL::ComPtr;

inline constexpr uint32_t MAX_LAMPS = 128u;
inline constexpr UINT LAMP_SLOT = 2u;    // g_LightParam in every lamp shader
inline constexpr UINT LAMP_BYTES = 256u;  // what rain_light.cs_5_0.hlsl reads of it
inline constexpr size_t MAX_LAMP_BUFFERS = 16u;  // the game uses 4
inline constexpr UINT SCENE_SCALE_BYTES = 16u;  // g_CommonParameter.m_Misc2
inline constexpr UINT SCENE_SCALE_OFFSET = 3u * 16u;
inline constexpr UINT GRID_WIDTH = 96u;
inline constexpr UINT GRID_HEIGHT = 40u;
inline constexpr UINT GRID_DEPTH = 64u;  // one thread group
inline constexpr uint32_t GROUP_SIZE = 4u;

// Mapped memory is aligned at least like this, the game may count on it.
struct alignas(256) MemoryBlock {
  std::array<std::byte, 256> bytes;
};

struct LampBuffer {
  ComPtr<ID3D11Buffer> buffer;  // held: no other buffer gets its address
  UINT size = 0u;
  std::vector<MemoryBlock> memory;  // what the game wrote last
  void* mapped = nullptr;           // the buffer's own memory, from the map to the unmap
  bool is_written = false;          // in this scene
};

struct State {
  reshade::api::device* device = nullptr;  // first D3D11 device, see ao_full::State
  reshade::api::pipeline pass = {0u};
  ComPtr<ID3D11Buffer> lamps;
  ComPtr<ID3D11ShaderResourceView> lamps_view;
  ComPtr<ID3D11Buffer> shapes;
  ComPtr<ID3D11ShaderResourceView> shapes_view;
  ComPtr<ID3D11ShaderResourceView> grid_view;
  ComPtr<ID3D11UnorderedAccessView> grid_target;
  ComPtr<ID3D11SamplerState> sampler;
  ComPtr<ID3D11Buffer> scene_scale;
  bool has_scene_scale = false;
  std::vector<LampBuffer> lamp_buffers;
  std::array<std::array<std::byte, LAMP_BYTES>, MAX_LAMPS> lamp_data = {};
  std::array<uint32_t, MAX_LAMPS> lamp_shapes = {};
  uint32_t lamp_count = 0u;
  uint32_t width = 0u;  // of the scene
  uint32_t height = 0u;
  bool capturing = false;  // from the velocity pass to the first drops or flakes
  bool has_grid = false;   // from there to the end of the scene
};

inline State state;
inline std::atomic<DWORD> render_thread = 0u;  // the only one that touches the state
inline ShaderInjectData* injection = nullptr;
inline float setting_strength = 0.f;

inline bool Enabled() {
  return setting_strength > 0.f;
}

// Whether the bound render target has the scene's size: not the character window's preview.
inline bool DrawsIntoScene(ID3D11DeviceContext* context, uint32_t width, uint32_t height) {
  ComPtr<ID3D11RenderTargetView> target;
  context->OMGetRenderTargets(1u, &target, nullptr);
  if (target == nullptr) return false;
  ComPtr<ID3D11Resource> resource;
  target->GetResource(&resource);
  ComPtr<ID3D11Texture2D> texture;
  if (FAILED(resource.As(&texture))) return false;
  D3D11_TEXTURE2D_DESC desc;
  texture->GetDesc(&desc);
  return desc.Width == width && desc.Height == height;
}

inline void EndScene() {
  state.capturing = false;
  state.has_grid = false;
}

// Behind the velocity pass, before the lamps.
inline void BeginScene(bool has_weather, uint32_t width, uint32_t height) {
  render_thread = GetCurrentThreadId();
  state.capturing = has_weather && Enabled() && state.pass.handle != 0u;
  state.has_grid = false;
  state.lamp_count = 0u;
  state.width = width;
  state.height = height;
  for (auto& lamp_buffer : state.lamp_buffers) {
    lamp_buffer.is_written = false;
  }
}

inline bool CreateResources() {
  if (state.sampler != nullptr) return true;
  auto* device = reinterpret_cast<ID3D11Device*>(state.device->get_native());
  const D3D11_BUFFER_DESC lamps_desc = {
      .ByteWidth = MAX_LAMPS * LAMP_BYTES,
      .Usage = D3D11_USAGE_DEFAULT,
      .BindFlags = D3D11_BIND_SHADER_RESOURCE,
      .MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED,
      .StructureByteStride = 16u,
  };
  const D3D11_BUFFER_DESC shapes_desc = {
      .ByteWidth = sizeof(state.lamp_shapes),
      .Usage = D3D11_USAGE_DEFAULT,
      .BindFlags = D3D11_BIND_SHADER_RESOURCE,
      .MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED,
      .StructureByteStride = sizeof(uint32_t),
  };
  const D3D11_BUFFER_DESC scene_scale_desc = {
      .ByteWidth = SCENE_SCALE_BYTES,
      .Usage = D3D11_USAGE_DEFAULT,
      .BindFlags = D3D11_BIND_CONSTANT_BUFFER,
  };
  const D3D11_TEXTURE3D_DESC grid_desc = {
      .Width = GRID_WIDTH,
      .Height = GRID_HEIGHT,
      .Depth = GRID_DEPTH,
      .MipLevels = 1u,
      .Format = DXGI_FORMAT_R16G16B16A16_FLOAT,
      .Usage = D3D11_USAGE_DEFAULT,
      .BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS,
  };
  const D3D11_SAMPLER_DESC sampler_desc = {
      .Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR,
      .AddressU = D3D11_TEXTURE_ADDRESS_CLAMP,
      .AddressV = D3D11_TEXTURE_ADDRESS_CLAMP,
      .AddressW = D3D11_TEXTURE_ADDRESS_CLAMP,
      .ComparisonFunc = D3D11_COMPARISON_NEVER,
      .MaxLOD = D3D11_FLOAT32_MAX,
  };
  ComPtr<ID3D11Texture3D> grid;
  return SUCCEEDED(device->CreateBuffer(&lamps_desc, nullptr, &state.lamps))
         && SUCCEEDED(device->CreateShaderResourceView(state.lamps.Get(), nullptr, &state.lamps_view))
         && SUCCEEDED(device->CreateBuffer(&shapes_desc, nullptr, &state.shapes))
         && SUCCEEDED(device->CreateShaderResourceView(state.shapes.Get(), nullptr, &state.shapes_view))
         && SUCCEEDED(device->CreateBuffer(&scene_scale_desc, nullptr, &state.scene_scale))
         && SUCCEEDED(device->CreateTexture3D(&grid_desc, nullptr, &grid))
         && SUCCEEDED(device->CreateShaderResourceView(grid.Get(), nullptr, &state.grid_view))
         && SUCCEEDED(device->CreateUnorderedAccessView(grid.Get(), nullptr, &state.grid_target))
         && SUCCEEDED(device->CreateSamplerState(&sampler_desc, &state.sampler));
}

inline void OnMapBufferRegion(reshade::api::device* device, reshade::api::resource resource, uint64_t, uint64_t,
                              reshade::api::map_access access, void** data) {
  if (GetCurrentThreadId() != render_thread || !state.capturing || device != state.device) return;
  const auto lamp_buffer = std::ranges::find(state.lamp_buffers, reinterpret_cast<ID3D11Buffer*>(resource.handle),
                                             [](const LampBuffer& entry) { return entry.buffer.Get(); });
  if (lamp_buffer == state.lamp_buffers.end()) return;
  lamp_buffer->is_written = false;
  if (access != reshade::api::map_access::write_discard) return;  // the rest of it has to stay
  lamp_buffer->mapped = std::exchange(*data, lamp_buffer->memory.data());
}

inline void OnUnmapBufferRegion(reshade::api::device* device, reshade::api::resource resource) {
  if (GetCurrentThreadId() != render_thread || device != state.device) return;
  for (auto& lamp_buffer : state.lamp_buffers) {
    if (lamp_buffer.mapped == nullptr || reinterpret_cast<uint64_t>(lamp_buffer.buffer.Get()) != resource.handle) {
      continue;
    }
    std::memcpy(lamp_buffer.mapped, lamp_buffer.memory.data(), lamp_buffer.size);
    lamp_buffer.mapped = nullptr;
    lamp_buffer.is_written = true;
  }
}

// Keeps a lamp's data at its draw. The first lamp of a buffer not seen before is missing for one frame.
inline bool OnDrawIndexed(reshade::api::command_list* cmd_list, uint32_t, uint32_t, uint32_t, int32_t, uint32_t) {
  if (GetCurrentThreadId() != render_thread || !state.capturing || state.lamp_count == MAX_LAMPS
      || cmd_list->get_device() != state.device) {
    return false;
  }
  const uint32_t hash =
      renodx::utils::state::GetCurrentShaderHash(cmd_list, reshade::api::pipeline_stage::pixel_shader);
  const auto* lamp = std::ranges::lower_bound(lamp_shapes::LAMPS, hash, {}, &std::pair<uint32_t, uint8_t>::first);
  if (lamp == std::end(lamp_shapes::LAMPS) || lamp->first != hash) return false;
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  if (!DrawsIntoScene(context, state.width, state.height)) return false;

  ComPtr<ID3D11Buffer> source;
  context->PSGetConstantBuffers(LAMP_SLOT, 1u, &source);
  if (source == nullptr) return false;
  const auto lamp_buffer = std::ranges::find(state.lamp_buffers, source.Get(),
                                             [](const LampBuffer& entry) { return entry.buffer.Get(); });
  if (lamp_buffer == state.lamp_buffers.end()) {
    D3D11_BUFFER_DESC desc;
    source->GetDesc(&desc);
    if (desc.Usage != D3D11_USAGE_DYNAMIC || desc.ByteWidth < LAMP_BYTES) return false;
    if (state.lamp_buffers.size() >= MAX_LAMP_BUFFERS) {
      std::erase_if(state.lamp_buffers, [](const LampBuffer& entry) { return entry.mapped == nullptr; });
    }
    state.lamp_buffers.push_back({
        .buffer = source,
        .size = desc.ByteWidth,
        .memory = std::vector<MemoryBlock>((desc.ByteWidth + sizeof(MemoryBlock) - 1u) / sizeof(MemoryBlock)),
    });
    return false;
  }
  if (!lamp_buffer->is_written) return false;
  std::memcpy(state.lamp_data[state.lamp_count].data(), lamp_buffer->memory.data(), LAMP_BYTES);
  state.lamp_shapes[state.lamp_count] = lamp->second;
  ++state.lamp_count;
  return false;
}

// At the background composite: the scale it writes the scene's colors with (the splashes' shaders don't have it).
inline void OnBackgroundCompositeDraw(reshade::api::command_list* cmd_list) {
  if (GetCurrentThreadId() != render_thread || !state.capturing || cmd_list->get_device() != state.device) return;
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  if (!DrawsIntoScene(context, state.width, state.height)) return;
  if (!CreateResources()) {
    state.capturing = false;
    return;
  }
  ComPtr<ID3D11Buffer> source;
  context->PSGetConstantBuffers(0u, 1u, &source);  // g_CommonParameter
  if (source == nullptr) return;
  D3D11_BUFFER_DESC desc;
  source->GetDesc(&desc);
  if (desc.ByteWidth < SCENE_SCALE_OFFSET + SCENE_SCALE_BYTES) return;
  const D3D11_BOX box = {
      .left = SCENE_SCALE_OFFSET,
      .top = 0u,
      .front = 0u,
      .right = SCENE_SCALE_OFFSET + SCENE_SCALE_BYTES,
      .bottom = 1u,
      .back = 1u,
  };
  context->CopySubresourceRegion(state.scene_scale.Get(), 0u, 0u, 0u, 0u, source.Get(), 0u, &box);
  state.has_scene_scale = true;
}

// Before the first drops or flakes of the scene. scene_constants: puddles_camera.hlsli, SCENE_CONSTANTS_REGISTER.
inline void Build(reshade::api::command_list* cmd_list, ID3D11Buffer* scene_constants) {
  if (!state.capturing) return;
  state.capturing = false;
  if (state.lamp_count == 0u || !state.has_scene_scale) return;
  const performance::Scope scope(cmd_list, performance::RAIN_LIGHT);
  const ComputeBackup compute_backup(cmd_list);
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  const D3D11_BOX used = {
      .left = 0u, .top = 0u, .front = 0u, .right = state.lamp_count * LAMP_BYTES, .bottom = 1u, .back = 1u};
  context->UpdateSubresource(state.lamps.Get(), 0u, &used, state.lamp_data.data(), 0u, 0u);
  context->UpdateSubresource(state.shapes.Get(), 0u, nullptr, state.lamp_shapes.data(), 0u, 0u);
  const std::array<ID3D11ShaderResourceView*, 2> views = {state.lamps_view.Get(), state.shapes_view.Get()};
  const std::array<ID3D11Buffer*, 2> constants = {scene_constants, state.scene_scale.Get()};
  context->CSSetConstantBuffers(0u, static_cast<UINT>(constants.size()), constants.data());
  context->CSSetShaderResources(0u, static_cast<UINT>(views.size()), views.data());
  context->CSSetUnorderedAccessViews(0u, 1u, state.grid_target.GetAddressOf(), nullptr);
  injection->custom_pass_0 = setting_strength;
  injection->custom_pass_1 = static_cast<float>(state.lamp_count);
  ao_full::Dispatch(cmd_list, state.pass, GRID_WIDTH, GRID_HEIGHT, GROUP_SIZE);
  injection->custom_pass_0 = 0.f;
  injection->custom_pass_1 = 0.f;
  state.has_grid = true;
}

inline void OnInitDevice(reshade::api::device* device) {
  if (device->get_api() != reshade::api::device_api::d3d11 || state.device != nullptr) return;
  state.device = device;
  state.pass = ao_full::CreateComputePipeline(device, __rain_light);
}

inline void OnDestroyDevice(reshade::api::device* device) {
  if (device != state.device) return;
  if (state.pass.handle != 0u) {
    device->destroy_pipeline(state.pass);
  }
  state = {};
}

inline void Use(DWORD fdw_reason, ShaderInjectData* data) {
  switch (fdw_reason) {
    case DLL_PROCESS_ATTACH:
      injection = data;
      reshade::register_event<reshade::addon_event::init_device>(OnInitDevice);
      reshade::register_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      reshade::register_event<reshade::addon_event::map_buffer_region>(OnMapBufferRegion);
      reshade::register_event<reshade::addon_event::unmap_buffer_region>(OnUnmapBufferRegion);
      reshade::register_event<reshade::addon_event::draw_indexed>(OnDrawIndexed);
      break;
    case DLL_PROCESS_DETACH:
      reshade::unregister_event<reshade::addon_event::init_device>(OnInitDevice);
      reshade::unregister_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      reshade::unregister_event<reshade::addon_event::map_buffer_region>(OnMapBufferRegion);
      reshade::unregister_event<reshade::addon_event::unmap_buffer_region>(OnUnmapBufferRegion);
      reshade::unregister_event<reshade::addon_event::draw_indexed>(OnDrawIndexed);
      break;
  }
}

}  // namespace rain_light
