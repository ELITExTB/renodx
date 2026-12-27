/*
 * External compressed material shader pack (renodx\ffxiv-materials.pak next to the add-on).
 *
 * Character and object materials are ~4,000 pixel shader permutations; embedding them in addon.cpp
 * would inflate the binary by >100 MB and slow down every build. Instead scripts/build_material_pack.py
 * compiles them offline into one Windows-LZMS compressed archive (Cabinet.lib, standard since Windows 8).
 * At DLL_PROCESS_ATTACH the pack is validated (magic, version, payload CRC32, contiguous index coverage,
 * per-entry DXBC header/size, unique non-zero hashes, known flags) before any shader is registered into
 * custom_shaders. When the file is absent or invalid the mod runs normally on the world composite alone.
 */

#pragma once

#include <Windows.h>
#include <compressapi.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <new>
#include <span>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include <include/reshade.hpp>

#include "./ao_full.hpp"
#include "./pupils.hpp"
#include "./shared.h"

#pragma comment(lib, "Cabinet.lib")

namespace material_pack {

inline constexpr uint32_t kBentNormalSlot = 24u;  // highest native material PS SRV slot is t22
inline constexpr std::array<char, 4> kMagic = {'R', 'X', 'M', 'P'};
inline constexpr std::array<char, 4> kDxbcMagic = {'D', 'X', 'B', 'C'};
inline constexpr uint32_t kVersion = 2u;
inline constexpr uint32_t kAlgoLzms = COMPRESS_ALGORITHM_LZMS;
inline constexpr uint32_t kFlagIris = 1u;
inline constexpr uint32_t kFlagMultiBounce = 2u;
inline constexpr uint32_t kKnownFlagsMask = kFlagIris | kFlagMultiBounce;
inline constexpr uint32_t kMaxEntryCount = 65536u;
inline constexpr uint32_t kMinDxbcBytes = 32u;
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
  bool has_multi_bounce = false;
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

inline void Unload(std::string status_text = "not installed (world only)") {
  state.entries.clear();
  state.buffer.clear();
  state.buffer.shrink_to_fit();
  state.status = std::move(status_text);
  injection = nullptr;
}

inline void Load(HMODULE addon_module, ShaderInjectData* data) {
  Unload();
  injection = data;
  if (addon_module == nullptr) return;

  try {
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
    const uint64_t min_uncompressed_bytes =
        static_cast<uint64_t>(header.entry_count) * (sizeof(PackEntry) + kMinDxbcBytes);
    if (std::memcmp(header.magic, kMagic.data(), kMagic.size()) == 0 && header.version == 1u) {
      state.status = "outdated pack v1 — update ffxiv-materials.pak (world only)";
      reshade::log::message(reshade::log::level::warning,
                            "ffxiv: renodx\\ffxiv-materials.pak is format v1 (expected v2); update the pack");
      return;
    }
    if (std::memcmp(header.magic, kMagic.data(), kMagic.size()) != 0 || header.version != kVersion
        || header.compressed_algo != kAlgoLzms || header.flags != 0u
        || header.entry_count == 0u || header.entry_count > kMaxEntryCount
        || header.uncompressed_bytes > kMaxUncompressedBytes || header.uncompressed_bytes < min_uncompressed_bytes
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

    struct DecompressorGuard {
      DECOMPRESSOR_HANDLE handle = nullptr;
      ~DecompressorGuard() {
        if (handle != nullptr) {
          CloseDecompressor(handle);
        }
      }
    };

    DecompressorGuard decompressor;
    std::vector<uint8_t> uncompressed(header.uncompressed_bytes);
    SIZE_T out_size = 0u;
    if (CreateDecompressor(kAlgoLzms, nullptr, &decompressor.handle) == FALSE
        || Decompress(decompressor.handle, compressed.data(), compressed.size(), uncompressed.data(),
                      uncompressed.size(), &out_size)
               == FALSE
        || out_size != header.uncompressed_bytes) {
      state.status = "pack decompression failed (world only)";
      reshade::log::message(reshade::log::level::warning,
                            "ffxiv: renodx\\ffxiv-materials.pak LZMS decompression failed");
      return;
    }

    const uint64_t table_bytes = static_cast<uint64_t>(header.entry_count) * sizeof(PackEntry);
    const size_t blob_bytes = uncompressed.size() - static_cast<size_t>(table_bytes);
    const uint8_t* const blob_base = uncompressed.data() + static_cast<size_t>(table_bytes);

    std::vector<ShaderEntry> entries;
    entries.reserve(header.entry_count);
    std::unordered_set<uint32_t> seen;
    seen.reserve(header.entry_count);
    uint64_t expected_offset = 0u;
    for (uint32_t i = 0u; i < header.entry_count; ++i) {
      PackEntry raw_entry = {};
      std::memcpy(&raw_entry, uncompressed.data() + static_cast<size_t>(i) * sizeof(PackEntry), sizeof(PackEntry));
      if (raw_entry.crc32 == 0u || (raw_entry.flags & ~kKnownFlagsMask) != 0u
          || raw_entry.offset != expected_offset || raw_entry.size < kMinDxbcBytes
          || raw_entry.size > blob_bytes - raw_entry.offset || !seen.insert(raw_entry.crc32).second) {
        state.status = "corrupt pack entry (world only)";
        reshade::log::message(reshade::log::level::warning,
                              "ffxiv: renodx\\ffxiv-materials.pak contains invalid entry");
        return;
      }
      const uint8_t* const dxbc = blob_base + raw_entry.offset;
      uint32_t dxbc_total_size = 0u;
      std::memcpy(&dxbc_total_size, dxbc + 24u, sizeof(dxbc_total_size));
      if (std::memcmp(dxbc, kDxbcMagic.data(), kDxbcMagic.size()) != 0 || dxbc_total_size != raw_entry.size) {
        state.status = "corrupt pack shader bytecode (world only)";
        reshade::log::message(reshade::log::level::warning,
                              "ffxiv: renodx\\ffxiv-materials.pak entry failed DXBC header check");
        return;
      }
      entries.push_back(ShaderEntry{
          .crc32 = raw_entry.crc32,
          .code = std::span<const uint8_t>(dxbc, raw_entry.size),
          .is_iris = (raw_entry.flags & kFlagIris) != 0u,
          .has_multi_bounce = (raw_entry.flags & kFlagMultiBounce) != 0u,
      });
      expected_offset += raw_entry.size;
    }
    if (expected_offset != blob_bytes) {
      state.status = "corrupt pack layout (world only)";
      reshade::log::message(reshade::log::level::warning,
                            "ffxiv: renodx\\ffxiv-materials.pak payload size does not match entry table");
      return;
    }

    state.buffer = std::move(uncompressed);
    state.entries = std::move(entries);
    state.status = std::to_string(state.entries.size()) + " loaded (renodx\\ffxiv-materials.pak)";
    reshade::log::message(reshade::log::level::info,
                          ("ffxiv: loaded " + std::to_string(state.entries.size())
                           + " material shaders from renodx\\ffxiv-materials.pak")
                              .c_str());
  } catch (const std::bad_alloc&) {
    Unload("out of memory loading pack (world only)");
    reshade::log::message(reshade::log::level::warning,
                          "ffxiv: out of memory while loading renodx\\ffxiv-materials.pak");
  }
}

template <bool kIsIris, bool kHasMultiBounce>
inline bool OnReplace(reshade::api::command_list*) {
  if (injection == nullptr) return false;
  if constexpr (kIsIris) {
    if (pupils::Enabled()) return true;
  }
  if constexpr (kHasMultiBounce) {
    if (injection->custom_ao_multi_bounce > 0.f) return true;
  }
  return ao_full::BentNormalsActive()
         && (injection->custom_ao_bent_normals > 0.f || injection->custom_ao_specular_occlusion > 0.f);
}

inline thread_local bool bound_bent_slot = false;

template <bool kIsIris, bool kHasMultiBounce>
inline bool OnDraw(reshade::api::command_list* cmd_list) {
  bound_bent_slot = false;
  if (!OnReplace<kIsIris, kHasMultiBounce>(cmd_list)) return true;
  // Whenever the replacement shader will run and its HLSL LoadBentNormal check can touch t24,
  // explicitly bind MaterialBentNormalView (which yields null when bent normals are inactive or
  // RT0 size mismatches) so no stale foreign SRV on t24 can ever be sampled.
  const bool shader_reads_bent =
      injection->custom_ao_bent_normals > 0.f || injection->custom_ao_specular_occlusion > 0.f;
  if (!shader_reads_bent) return true;
  const auto view = ao_full::MaterialBentNormalView(cmd_list);
  cmd_list->push_descriptors(
      reshade::api::shader_stage::pixel, reshade::api::pipeline_layout{0u}, 0,
      reshade::api::descriptor_table_update{{}, kBentNormalSlot, 0, 1,
                                            reshade::api::descriptor_type::texture_shader_resource_view, &view});
  bound_bent_slot = true;
  return true;
}

inline void OnDrawn(reshade::api::command_list* cmd_list) {
  if (!bound_bent_slot) return;
  bound_bent_slot = false;
  const reshade::api::resource_view null_view = {0u};
  cmd_list->push_descriptors(
      reshade::api::shader_stage::pixel, reshade::api::pipeline_layout{0u}, 0,
      reshade::api::descriptor_table_update{{}, kBentNormalSlot, 0, 1,
                                            reshade::api::descriptor_type::texture_shader_resource_view, &null_view});
}

}  // namespace material_pack
