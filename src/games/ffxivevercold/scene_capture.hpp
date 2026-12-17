#pragma once

// Scene EXR capture: saves the image the tone mappers get (scene linear BT.709, game white = 1,
// before exposure, Hue Shift and the LUTs, without the UI) as an OpenEXR file, for tuning tone
// mappers outside the game (e.g. Jon's Prism Primary & Grading Tester, which reads scene linear EXRs).
// The button sets custom_scene_capture; the tone map pass (Tonemap_0x85E777EF) then writes that
// signal instead of its output for one draw, OnToneMapDrawn copies its render target to the CPU and
// clears the flag again (that one frame shows the raw image). Written as uncompressed half float
// RGB with BT.709 / D65 chromaticities, so tools don't fall back to ACES primaries.

#include <d3d11_1.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <include/reshade.hpp>

#include "./shader_injection.hpp"
#include "./shared.h"

namespace scene_capture {

inline std::filesystem::path last_file;

inline void Request() {
  shader_injection.custom_scene_capture = 1.f;
}

namespace exr {

inline void Bytes(std::vector<uint8_t>* out, const void* data, size_t size) {
  const auto* bytes = static_cast<const uint8_t*>(data);
  out->insert(out->end(), bytes, bytes + size);
}

template <typename T>
inline void Value(std::vector<uint8_t>* out, T value) {
  Bytes(out, &value, sizeof(value));
}

inline void Attribute(std::vector<uint8_t>* out, const char* name, const char* type, const std::vector<uint8_t>& value) {
  Bytes(out, name, std::strlen(name) + 1u);
  Bytes(out, type, std::strlen(type) + 1u);
  Value(out, static_cast<int32_t>(value.size()));
  Bytes(out, value.data(), value.size());
}

// rgba: width * height half floats per channel, interleaved RGBA with row_pitch bytes per row.
inline bool Write(const std::filesystem::path& path, const uint8_t* rgba, uint32_t row_pitch, int32_t width, int32_t height) {
  std::vector<uint8_t> file;
  Value(&file, static_cast<uint32_t>(20000630u));  // magic
  Value(&file, static_cast<uint32_t>(2u));         // version 2, single part scan lines

  std::vector<uint8_t> channels;
  for (const char* name : {"B", "G", "R"}) {  // channels sorted by name
    Bytes(&channels, name, 2u);
    Value(&channels, static_cast<int32_t>(1));  // HALF
    Value(&channels, static_cast<uint32_t>(0u));  // pLinear + reserved
    Value(&channels, static_cast<int32_t>(1));  // x sampling
    Value(&channels, static_cast<int32_t>(1));  // y sampling
  }
  channels.push_back(0u);
  Attribute(&file, "channels", "chlist", channels);

  std::vector<uint8_t> chromaticities;
  for (float value : {0.64f, 0.33f, 0.30f, 0.60f, 0.15f, 0.06f, 0.3127f, 0.3290f}) Value(&chromaticities, value);
  Attribute(&file, "chromaticities", "chromaticities", chromaticities);
  Attribute(&file, "compression", "compression", {0u});  // none

  std::vector<uint8_t> window;
  for (int32_t value : {0, 0, width - 1, height - 1}) Value(&window, value);
  Attribute(&file, "dataWindow", "box2i", window);
  Attribute(&file, "displayWindow", "box2i", window);
  Attribute(&file, "lineOrder", "lineOrder", {0u});  // increasing y

  std::vector<uint8_t> one;
  Value(&one, 1.f);
  Attribute(&file, "pixelAspectRatio", "float", one);
  std::vector<uint8_t> center;
  Value(&center, 0.f);
  Value(&center, 0.f);
  Attribute(&file, "screenWindowCenter", "v2f", center);
  Attribute(&file, "screenWindowWidth", "float", one);
  file.push_back(0u);  // end of header

  const uint64_t line_bytes = 8u + 3u * 2u * static_cast<uint64_t>(width);
  const uint64_t table_end = file.size() + 8u * static_cast<uint64_t>(height);
  for (int32_t y = 0; y < height; ++y) Value(&file, table_end + line_bytes * static_cast<uint64_t>(y));

  file.reserve(file.size() + line_bytes * static_cast<uint64_t>(height));
  for (int32_t y = 0; y < height; ++y) {
    Value(&file, y);
    Value(&file, static_cast<int32_t>(3 * 2 * width));
    const auto* row = reinterpret_cast<const uint16_t*>(rgba + static_cast<size_t>(row_pitch) * y);
    for (int channel : {2, 1, 0}) {  // B, G, R
      for (int32_t x = 0; x < width; ++x) Value(&file, row[x * 4 + channel]);
    }
  }

  std::ofstream stream(path, std::ios::binary);
  if (!stream) return false;
  stream.write(reinterpret_cast<const char*>(file.data()), static_cast<std::streamsize>(file.size()));
  return stream.good();
}

}  // namespace exr

inline std::filesystem::path NewPath() {
  const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
  std::tm local = {};
  localtime_s(&local, &now);
  char name[64];
  std::strftime(name, sizeof(name), "FINAL_FANTASY_XIV_%Y-%m-%d_%H-%M-%S_scene.exr", &local);
  return std::filesystem::current_path() / name;
}

// Behind the tone map draw: copies its render target (the scene signal while capturing) and writes it.
inline void OnToneMapDrawn(reshade::api::command_list* cmd_list) {
  if (shader_injection.custom_scene_capture == 0.f) return;
  shader_injection.custom_scene_capture = 0.f;

  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv;
  context->OMGetRenderTargets(1u, rtv.GetAddressOf(), nullptr);
  if (rtv == nullptr) return;
  Microsoft::WRL::ComPtr<ID3D11Resource> resource;
  rtv->GetResource(resource.GetAddressOf());
  Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
  if (FAILED(resource.As(&texture))) return;
  D3D11_TEXTURE2D_DESC desc = {};
  texture->GetDesc(&desc);
  if ((desc.Format != DXGI_FORMAT_R16G16B16A16_FLOAT && desc.Format != DXGI_FORMAT_R16G16B16A16_TYPELESS)
      || desc.SampleDesc.Count != 1u) {
    reshade::log::message(reshade::log::level::warning, "ffxivevercold: scene capture skipped, the tone map target is not RGBA16F");
    return;
  }

  // With DLSS / FSR the game renders into a corner of full size targets: keep only the viewport.
  D3D11_VIEWPORT viewport = {};
  UINT viewport_count = 1u;
  context->RSGetViewports(&viewport_count, &viewport);
  int32_t width = static_cast<int32_t>(desc.Width);
  int32_t height = static_cast<int32_t>(desc.Height);
  if (viewport_count != 0u && viewport.Width >= 1.f && viewport.Height >= 1.f) {
    width = std::min(width, static_cast<int32_t>(std::lround(viewport.TopLeftX + viewport.Width)));
    height = std::min(height, static_cast<int32_t>(std::lround(viewport.TopLeftY + viewport.Height)));
  }

  D3D11_TEXTURE2D_DESC staging_desc = desc;
  staging_desc.MipLevels = 1u;
  staging_desc.ArraySize = 1u;
  staging_desc.Usage = D3D11_USAGE_STAGING;
  staging_desc.BindFlags = 0u;
  staging_desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  staging_desc.MiscFlags = 0u;
  Microsoft::WRL::ComPtr<ID3D11Device> device;
  context->GetDevice(device.GetAddressOf());
  Microsoft::WRL::ComPtr<ID3D11Texture2D> staging;
  if (FAILED(device->CreateTexture2D(&staging_desc, nullptr, staging.GetAddressOf()))) return;
  context->CopySubresourceRegion(staging.Get(), 0u, 0u, 0u, 0u, texture.Get(), 0u, nullptr);

  D3D11_MAPPED_SUBRESOURCE mapped = {};
  if (FAILED(context->Map(staging.Get(), 0u, D3D11_MAP_READ, 0u, &mapped))) return;
  const std::filesystem::path path = NewPath();
  const bool written = exr::Write(path, static_cast<const uint8_t*>(mapped.pData), mapped.RowPitch, width, height);
  context->Unmap(staging.Get(), 0u);

  if (written) {
    last_file = path;
    reshade::log::message(reshade::log::level::info, ("ffxivevercold: scene EXR saved to " + path.string()).c_str());
  } else {
    reshade::log::message(reshade::log::level::error, ("ffxivevercold: could not write " + path.string()).c_str());
  }
}

}  // namespace scene_capture
