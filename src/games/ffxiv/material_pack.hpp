/*
 * External compressed material shader pack (renodx\ffxiv-materials.pak next to the add-on).
 *
 * Character and object materials are ~4,000 pixel shader permutations; embedding them in addon.cpp
 * would inflate the binary by >100 MB and slow down every build. Instead scripts/build_material_pack.py
 * compiles them offline into one Windows-LZMS compressed archive (cabinet.dll, zero extra third-party
 * dependencies). At DLL_PROCESS_ATTACH the pack is validated (magic, version, payload CRC32, bounds)
 * and registered into custom_shaders. When the file is absent or invalid the mod runs normally on
 * the world composite alone.
 */

#pragma once

#include <Windows.h>
#include <compressapi.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include <include/reshade.hpp>

#include "./ao_full.hpp"
#include "./pupils.hpp"
#include "./shared.h"

namespace material_pack {

inline constexpr uint32_t kBentNormalSlot = 24u;  // highest native material PS SRV slot is t22
inline constexpr std::array<char, 4> kMagic = {'R', 'X', 'M', 'P'};
inline constexpr uint32_t kVersion = 1u;
inline constexpr uint32_t kAlgoLzms = COMPRESS_ALGORITHM_LZMS;
inline constexpr uint32_t kFlagIris = 1u;
inline constexpr size_t kMaxPackBytes = 256u * 1024u * 1024u;
inline constexpr size_t kMaxUncompressedBytes = 512u * 1024u * 1024u;

struct PackHeader {
  char magic[4];
  uint32_t version;
  uint32_t entry_count;
  uint32_t compressed_algo;
  uint32_t uncompressed_bytes;
  uint32_t compressed_bytes;
  uint32_t payload_crc32;
  uint32_t flags;
};
static_assert(sizeof(PackHeader) == 32u);

struct PackEntry {
  uint32_t crc32;
  uint32_t offset;
  uint32_t size;
  uint32_t flags;
};
static_assert(sizeof(PackEntry) == 16u);

struct ShaderEntry {
  uint32_t crc32 = 0u;
  std::span<const uint8_t> code;
  bool is_iris = false;
};

struct State {
  std::vector<uint8_t> buffer;
  std::vector<ShaderEntry> entries;
  std::string status = "not installed (world only)";
};

inline State state;
inline ShaderInjectData* injection = nullptr;

inline bool Loaded() {
  return !state.entries.empty();
}

inline const std::string& StatusText() {
  return state.status;
}

inline void Unload() {
  state.entries.clear();
  state.buffer.clear();
  state.buffer.shrink_to_fit();
  state.status = "not installed (world only)";
  injection = nullptr;
}

inline void Load(HMODULE addon_module, ShaderInjectData* data) {
  Unload();
  injection = data;
  if (addon_module == nullptr) return;

  std::array<wchar_t, 1024> module_path = {};
  const DWORD path_len = GetModuleFileNameW(addon_module, module_path.data(), static_cast<DWORD>(module_path.size()));
  if (path_len == 0u || path_len >= module_path.size()) return;

  const std::filesystem::path pak_path =
      std::filesystem::path(module_path.data()).parent_path() / L"renodx" / L"ffxiv-materials.pak";
  std::error_code ec;
  if (!std::filesystem::is_regular_file(pak_path, ec)) return;

  const auto file_size = std::filesystem::file_size(pak_path, ec);
  if (ec || file_size < sizeof(PackHeader) || file_size > kMaxPackBytes) {
    state.status = "invalid pack size (world only)";
    reshade::log::message(reshade::log::level::warning, "ffxiv: renodx\\ffxiv-materials.pak has invalid size");
    return;
  }

  std::ifstream file(pak_path, std::ios::binary);
  if (!file) {
    state.status = "could not open pack (world only)";
    return;
  }

  PackHeader header = {};
  if (!file.read(reinterpret_cast<char*>(&header), sizeof(header))) {
    state.status = "unreadable pack header (world only)";
    return;
  }
  if (std::memcmp(header.magic, kMagic.data(), kMagic.size()) != 0 || header.version != kVersion
      || header.compressed_algo != kAlgoLzms || header.entry_count == 0u
      || header.uncompressed_bytes == 0u || header.uncompressed_bytes > kMaxUncompressedBytes
      || static_cast<uint64_t>(sizeof(PackHeader)) + header.compressed_bytes != file_size) {
    state.status = "incompatible or corrupt pack header (world only)";
    reshade::log::message(reshade::log::level::warning,
                          "ffxiv: renodx\\ffxiv-materials.pak header mismatch or unsupported version");
    return;
  }

  std::vector<uint8_t> compressed(header.compressed_bytes);
  if (!file.read(reinterpret_cast<char*>(compressed.data()), static_cast<std::streamsize>(compressed.size()))) {
    state.status = "truncated pack file (world only)";
    return;
  }

  // Standard IEEE 802.3 CRC32 (matches Python zlib.crc32).
  uint32_t crc = 0xFFFFFFFFu;
  for (const uint8_t byte : compressed) {
    crc ^= byte;
    for (int bit = 0; bit < 8; ++bit) {
      crc = ((crc & 1u) != 0u ? (crc >> 1u) ^ 0xEDB88320u : (crc >> 1u));
    }
  }
  if (~crc != header.payload_crc32) {
    state.status = "corrupt pack checksum (world only)";
    reshade::log::message(reshade::log::level::warning, "ffxiv: renodx\\ffxiv-materials.pak CRC32 mismatch");
    return;
  }

  using CreateDecompressorFn = BOOL(WINAPI*)(DWORD, PCOMPRESS_ALLOCATION_ROUTINES, PDECOMPRESSOR_HANDLE);
  using DecompressFn = BOOL(WINAPI*)(DECOMPRESSOR_HANDLE, LPCVOID, SIZE_T, PVOID, SIZE_T, PSIZE_T);
  using CloseDecompressorFn = BOOL(WINAPI*)(DECOMPRESSOR_HANDLE);

  HMODULE cabinet = LoadLibraryW(L"cabinet.dll");
  if (cabinet == nullptr) {
    state.status = "cabinet.dll unavailable (world only)";
    return;
  }
  const auto create_decompressor =
      reinterpret_cast<CreateDecompressorFn>(GetProcAddress(cabinet, "CreateDecompressor"));
  const auto decompress = reinterpret_cast<DecompressFn>(GetProcAddress(cabinet, "Decompress"));
  const auto close_decompressor = reinterpret_cast<CloseDecompressorFn>(GetProcAddress(cabinet, "CloseDecompressor"));
  if (create_decompressor == nullptr || decompress == nullptr || close_decompressor == nullptr) {
    FreeLibrary(cabinet);
    state.status = "LZMS decompression unsupported (world only)";
    return;
  }

  DECOMPRESSOR_HANDLE decompressor = nullptr;
  std::vector<uint8_t> uncompressed(header.uncompressed_bytes);
  SIZE_T out_size = 0u;
  const bool decompressed_ok =
      create_decompressor(kAlgoLzms, nullptr, &decompressor) != FALSE
      && decompress(decompressor, compressed.data(), compressed.size(), uncompressed.data(), uncompressed.size(),
                    &out_size)
             != FALSE
      && out_size == header.uncompressed_bytes;
  if (decompressor != nullptr) {
    close_decompressor(decompressor);
  }
  FreeLibrary(cabinet);
  if (!decompressed_ok) {
    state.status = "pack decompression failed (world only)";
    reshade::log::message(reshade::log::level::warning, "ffxiv: renodx\\ffxiv-materials.pak LZMS decompression failed");
    return;
  }

  const uint64_t table_bytes = static_cast<uint64_t>(header.entry_count) * sizeof(PackEntry);
  if (table_bytes >= uncompressed.size()) {
    state.status = "corrupt pack index (world only)";
    return;
  }
  const size_t blob_bytes = uncompressed.size() - static_cast<size_t>(table_bytes);
  const uint8_t* const blob_base = uncompressed.data() + static_cast<size_t>(table_bytes);

  std::vector<ShaderEntry> entries;
  entries.reserve(header.entry_count);
  std::unordered_set<uint32_t> seen;
  seen.reserve(header.entry_count);
  for (uint32_t i = 0u; i < header.entry_count; ++i) {
    PackEntry raw_entry = {};
    std::memcpy(&raw_entry, uncompressed.data() + static_cast<size_t>(i) * sizeof(PackEntry), sizeof(PackEntry));
    if (raw_entry.size == 0u || raw_entry.offset > blob_bytes || raw_entry.size > blob_bytes - raw_entry.offset
        || !seen.insert(raw_entry.crc32).second) {
      state.status = "corrupt pack entry (world only)";
      reshade::log::message(reshade::log::level::warning, "ffxiv: renodx\\ffxiv-materials.pak contains invalid entry");
      return;
    }
    entries.push_back(ShaderEntry{
        .crc32 = raw_entry.crc32,
        .code = std::span<const uint8_t>(blob_base + raw_entry.offset, raw_entry.size),
        .is_iris = (raw_entry.flags & kFlagIris) != 0u,
    });
  }

  state.buffer = std::move(uncompressed);
  state.entries = std::move(entries);
  state.status = std::to_string(state.entries.size()) + " loaded (renodx\\ffxiv-materials.pak)";
  reshade::log::message(reshade::log::level::info,
                        ("ffxiv: loaded " + std::to_string(state.entries.size())
                         + " material shaders from renodx\\ffxiv-materials.pak")
                            .c_str());
}

inline bool OnMaterialReplace(reshade::api::command_list*) {
  if (injection == nullptr) return false;
  return injection->custom_ao_multi_bounce > 0.f
         || (ao_full::BentNormalsActive()
             && (injection->custom_ao_bent_normals > 0.f || injection->custom_ao_specular_occlusion > 0.f));
}

inline bool OnIrisMaterialReplace(reshade::api::command_list* cmd_list) {
  return pupils::Enabled() || OnMaterialReplace(cmd_list);
}

inline thread_local bool bound_bent_slot = false;

inline bool OnMaterialDraw(reshade::api::command_list* cmd_list) {
  bound_bent_slot = false;
  const bool need_bent = injection != nullptr && ao_full::BentNormalsActive()
                         && (injection->custom_ao_bent_normals > 0.f || injection->custom_ao_specular_occlusion > 0.f);
  if (!need_bent) return true;
  const auto view = ao_full::MaterialBentNormalView(cmd_list);
  cmd_list->push_descriptors(
      reshade::api::shader_stage::pixel, reshade::api::pipeline_layout{0u}, 0,
      reshade::api::descriptor_table_update{{}, kBentNormalSlot, 0, 1,
                                            reshade::api::descriptor_type::texture_shader_resource_view, &view});
  bound_bent_slot = true;
  return true;
}

inline void OnMaterialDrawn(reshade::api::command_list* cmd_list) {
  if (!bound_bent_slot) return;
  bound_bent_slot = false;
  const reshade::api::resource_view null_view = {0u};
  cmd_list->push_descriptors(
      reshade::api::shader_stage::pixel, reshade::api::pipeline_layout{0u}, 0,
      reshade::api::descriptor_table_update{{}, kBentNormalSlot, 0, 1,
                                            reshade::api::descriptor_type::texture_shader_resource_view, &null_view});
}

}  // namespace material_pack
