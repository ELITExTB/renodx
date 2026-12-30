/*
 * Shared loader for external compressed shader packs (renodx\*.pak next to the add-on).
 *
 * Large game shader permutation sets (e.g. ~4,000 material shaders, ~1,570 point light shaders)
 * are compiled offline into Windows-LZMS compressed RXMP v4 archives (Cabinet.lib, standard since
 * Windows 8) instead of being embedded in addon.cpp. Each pack is strictly validated (header,
 * version, payload CRC32, entry count, contiguous offset coverage, per-entry DXBC magic/size,
 * unique non-zero hashes, allowed flags) before any entry is exposed to callers. Packs built for
 * another ABI (shader_pack_abi.hpp: they would read wrong setting values) are refused.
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

#include "./shader_pack_abi.hpp"

#pragma comment(lib, "Cabinet.lib")

namespace shader_pack {

inline constexpr std::array<char, 4> kMagic = {'R', 'X', 'M', 'P'};
inline constexpr std::array<char, 4> kDxbcMagic = {'D', 'X', 'B', 'C'};
inline constexpr uint32_t kVersion = 4u;
inline constexpr uint32_t kTypeMaterials = 1u;
inline constexpr uint32_t kTypePointLights = 2u;
inline constexpr uint32_t kTypeParallax = 3u;
inline constexpr uint32_t kAlgoLzms = COMPRESS_ALGORITHM_LZMS;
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
  uint32_t pack_type;
  uint32_t abi_version;
  uint32_t pack_version;
};
static_assert(sizeof(PackHeader) == 40u);

struct PackEntry {
  uint32_t crc32;
  uint32_t offset;
  uint32_t size;
  uint32_t flags;
};
static_assert(sizeof(PackEntry) == 16u);

struct Entry {
  uint32_t crc32 = 0u;
  std::span<const uint8_t> code;
  uint32_t flags = 0u;
};

struct Pack {
  std::vector<uint8_t> buffer;
  std::vector<Entry> entries;
  std::string status = "not installed";

  bool Loaded() const { return !entries.empty(); }
  const std::string& StatusText() const { return status; }
};

inline void Unload(Pack* pack, std::string status_text = "not installed") {
  if (pack == nullptr) return;
  pack->entries.clear();
  pack->buffer.clear();
  pack->buffer.shrink_to_fit();
  pack->status = std::move(status_text);
}

inline void Load(Pack* pack, HMODULE addon_module, const wchar_t* filename, const char* display_name,
                 uint32_t expected_type, uint32_t allowed_flags, const char* fallback_label,
                 uint32_t min_pack_version = 1u) {
  if (pack == nullptr) return;
  const std::string fallback = (fallback_label != nullptr && fallback_label[0] != '\0'
                                    ? " (" + std::string(fallback_label) + ")"
                                    : std::string());
  Unload(pack, "not installed" + fallback);
  if (addon_module == nullptr || filename == nullptr || display_name == nullptr) return;

  const std::string rel_path = "renodx\\" + std::string(display_name);

  try {
    std::array<wchar_t, 1024> module_path = {};
    const DWORD path_len = GetModuleFileNameW(addon_module, module_path.data(), static_cast<DWORD>(module_path.size()));
    if (path_len == 0u || path_len >= module_path.size()) return;

    const std::filesystem::path pak_path =
        std::filesystem::path(module_path.data()).parent_path() / L"renodx" / filename;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(pak_path, ec)) return;

    const auto file_size = std::filesystem::file_size(pak_path, ec);
    if (ec || file_size < sizeof(PackHeader) || file_size > kMaxPackBytes) {
      pack->status = "invalid pack size" + fallback;
      reshade::log::message(reshade::log::level::warning, ("ffxiv: " + rel_path + " has invalid size").c_str());
      return;
    }

    std::ifstream file(pak_path, std::ios::binary);
    if (!file) {
      pack->status = "could not open pack" + fallback;
      return;
    }

    PackHeader header = {};
    if (!file.read(reinterpret_cast<char*>(&header), sizeof(header))) {
      pack->status = "unreadable pack header" + fallback;
      return;
    }
    const uint64_t min_uncompressed_bytes =
        static_cast<uint64_t>(header.entry_count) * (sizeof(PackEntry) + kMinDxbcBytes);
    if (std::memcmp(header.magic, kMagic.data(), kMagic.size()) == 0
        && header.version >= 1u && header.version < kVersion) {
      pack->status = "outdated pack v" + std::to_string(header.version) + " — update "
                     + std::string(display_name) + fallback;
      reshade::log::message(reshade::log::level::warning,
                            ("ffxiv: " + rel_path + " is format v" + std::to_string(header.version)
                             + " (expected v" + std::to_string(kVersion) + "); update the pack")
                                .c_str());
      return;
    }
    if (std::memcmp(header.magic, kMagic.data(), kMagic.size()) != 0 || header.version != kVersion
        || header.compressed_algo != kAlgoLzms || header.pack_type != expected_type
        || header.pack_version == 0u
        || header.entry_count == 0u || header.entry_count > kMaxEntryCount
        || header.uncompressed_bytes > kMaxUncompressedBytes || header.uncompressed_bytes < min_uncompressed_bytes
        || static_cast<uint64_t>(sizeof(PackHeader)) + header.compressed_bytes != file_size) {
      pack->status = "incompatible, wrong type, or corrupt pack header" + fallback;
      reshade::log::message(reshade::log::level::warning,
                            ("ffxiv: " + rel_path + " header mismatch, wrong pack type, or unsupported version")
                                .c_str());
      return;
    }
    const std::string version_text = "v" + std::to_string(header.abi_version) + "." + std::to_string(header.pack_version);
    if (header.abi_version != kAbiVersion) {
      const std::string update = (header.abi_version < kAbiVersion ? std::string(display_name) : "the add-on");
      pack->status = version_text + " doesn't match this add-on (needs v" + std::to_string(kAbiVersion) + ".x) — update "
                     + update + fallback;
      reshade::log::message(reshade::log::level::warning,
                            ("ffxiv: " + rel_path + " is " + version_text + ", this add-on needs v"
                             + std::to_string(kAbiVersion) + ".x; update " + update)
                                .c_str());
      return;
    }

    if (header.pack_version < min_pack_version) {
      const std::string needed_text = "v" + std::to_string(kAbiVersion) + "." + std::to_string(min_pack_version);
      pack->status = version_text + " is too old for this add-on (needs " + needed_text + ") — update "
                     + std::string(display_name) + fallback;
      reshade::log::message(reshade::log::level::warning,
                            ("ffxiv: " + rel_path + " is " + version_text + ", this add-on needs " + needed_text
                             + "; update the pack")
                                .c_str());
      return;
    }

    std::vector<uint8_t> compressed(header.compressed_bytes);
    if (!file.read(reinterpret_cast<char*>(compressed.data()), static_cast<std::streamsize>(compressed.size()))) {
      pack->status = "truncated pack file" + fallback;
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
      pack->status = "corrupt pack checksum" + fallback;
      reshade::log::message(reshade::log::level::warning, ("ffxiv: " + rel_path + " CRC32 mismatch").c_str());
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
      pack->status = "pack decompression failed" + fallback;
      reshade::log::message(reshade::log::level::warning,
                            ("ffxiv: " + rel_path + " LZMS decompression failed").c_str());
      return;
    }

    const uint64_t table_bytes = static_cast<uint64_t>(header.entry_count) * sizeof(PackEntry);
    const size_t blob_bytes = uncompressed.size() - static_cast<size_t>(table_bytes);
    const uint8_t* const blob_base = uncompressed.data() + static_cast<size_t>(table_bytes);

    std::vector<Entry> entries;
    entries.reserve(header.entry_count);
    std::unordered_set<uint32_t> seen;
    seen.reserve(header.entry_count);
    uint64_t expected_offset = 0u;
    for (uint32_t i = 0u; i < header.entry_count; ++i) {
      PackEntry raw_entry = {};
      std::memcpy(&raw_entry, uncompressed.data() + static_cast<size_t>(i) * sizeof(PackEntry), sizeof(PackEntry));
      if (raw_entry.crc32 == 0u || (raw_entry.flags & ~allowed_flags) != 0u
          || raw_entry.offset != expected_offset || raw_entry.size < kMinDxbcBytes
          || raw_entry.size > blob_bytes - raw_entry.offset || !seen.insert(raw_entry.crc32).second) {
        pack->status = "corrupt pack entry" + fallback;
        reshade::log::message(reshade::log::level::warning, ("ffxiv: " + rel_path + " contains invalid entry").c_str());
        return;
      }
      const uint8_t* const dxbc = blob_base + raw_entry.offset;
      uint32_t dxbc_total_size = 0u;
      std::memcpy(&dxbc_total_size, dxbc + 24u, sizeof(dxbc_total_size));
      if (std::memcmp(dxbc, kDxbcMagic.data(), kDxbcMagic.size()) != 0 || dxbc_total_size != raw_entry.size) {
        pack->status = "corrupt pack shader bytecode" + fallback;
        reshade::log::message(reshade::log::level::warning,
                              ("ffxiv: " + rel_path + " entry failed DXBC header check").c_str());
        return;
      }
      entries.push_back(Entry{
          .crc32 = raw_entry.crc32,
          .code = std::span<const uint8_t>(dxbc, raw_entry.size),
          .flags = raw_entry.flags,
      });
      expected_offset += raw_entry.size;
    }
    if (expected_offset != blob_bytes) {
      pack->status = "corrupt pack layout" + fallback;
      reshade::log::message(reshade::log::level::warning,
                            ("ffxiv: " + rel_path + " payload size does not match entry table").c_str());
      return;
    }

    pack->buffer = std::move(uncompressed);
    pack->entries = std::move(entries);
    pack->status = std::to_string(pack->entries.size()) + " loaded, " + version_text + " (" + rel_path + ")";
    if (header.pack_version < kPackVersion) {
      pack->status += " — newer pack v" + std::to_string(kAbiVersion) + "." + std::to_string(kPackVersion) + " available";
    }
    reshade::log::message(reshade::log::level::info,
                          ("ffxiv: loaded " + std::to_string(pack->entries.size()) + " shaders from " + rel_path + " "
                           + version_text)
                              .c_str());
  } catch (const std::bad_alloc&) {
    Unload(pack, "out of memory loading pack" + fallback);
    reshade::log::message(reshade::log::level::warning, ("ffxiv: out of memory while loading " + rel_path).c_str());
  }
}

}  // namespace shader_pack
