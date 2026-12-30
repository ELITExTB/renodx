/*
 * The menu's Info page: the setup a bug report needs (GPU, driver, resolution, display and output
 * mode, tone mapper, brightness in use, versions), each value copyable, and the preset hotkeys.
 */

#pragma once

#include <Windows.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include <deps/imgui/imgui.h>
#include <include/reshade.hpp>

#include "../../../utils/settings.hpp"
#include "../lighting/light_prepass.hpp"
#include "../materials/material_pack.hpp"
#include "../materials/parallax.hpp"
#include "./menu.hpp"
#include "./presets.hpp"
#include "../core/shader_injection.hpp"
#include "./update_check.hpp"
#include "../user_settings.hpp"

namespace info_page {

inline HMODULE addon_module = nullptr;  // the add-on's own module, for its version

// Info page of the menu: what a bug report needs. Each value can be clicked to copy it, or all at once.
inline void DrawInfo(reshade::api::effect_runtime* runtime) {
  update_check::Draw();

  std::vector<std::pair<std::string, std::string>> rows;
  auto* device = runtime->get_device();
  std::array<char, 256> gpu = {};
  if (device->get_property(reshade::api::device_properties::description, gpu.data())) {
    gpu.back() = '\0';
    rows.emplace_back("GPU", gpu.data());
  }
  uint32_t vendor = 0u;
  uint32_t driver = 0u;
  device->get_property(reshade::api::device_properties::vendor_id, &vendor);
  if (vendor == 0x10DEu && device->get_property(reshade::api::device_properties::driver_version, &driver) && driver != 0u) {
    rows.emplace_back("NVIDIA driver", std::to_string(driver / 100u) + "." + (driver % 100u < 10u ? "0" : "") + std::to_string(driver % 100u));
  }
  uint32_t width = 0u;
  uint32_t height = 0u;
  runtime->get_screenshot_width_and_height(&width, &height);
  rows.emplace_back("Resolution", std::to_string(width) + " x " + std::to_string(height));
  rows.emplace_back("Display", (user_settings::IsHdrDisplay() ? "HDR (Windows HDR on)" : "SDR (Windows HDR off)"));
  std::string output = (user_settings::use_hdr10 ? "HDR10" : "scRGB");
  if (user_settings::output_mode_setting->GetValue() != user_settings::active_output_mode) {
    output += " (restart pending)";
  }
  rows.emplace_back("Output", output);
  const auto* tone_mapper = renodx::utils::settings::FindSetting("ToneMapType");
  const int tone_mapper_index = std::clamp(static_cast<int>(shader_injection.tone_map_type), 0, static_cast<int>(tone_mapper->labels.size()) - 1);
  rows.emplace_back("Tone mapper", tone_mapper->labels[tone_mapper_index]);
  // The values the shaders use (80 each on an SDR display), not only what the sliders show.
  rows.emplace_back("Brightness in use (nits)",
                    "peak " + std::to_string(static_cast<int>(shader_injection.peak_white_nits))
                        + ", game " + std::to_string(static_cast<int>(shader_injection.diffuse_white_nits))
                        + ", UI " + std::to_string(static_cast<int>(shader_injection.graphics_white_nits)));
  rows.emplace_back("RenoDX FFXIV", (update_check::kVersion.empty()
                                         ? "dev build " + menu::LoadedVersion(addon_module)
                                         : "v" + std::string(update_check::kVersion)));
  rows.emplace_back("Point light shaders", light_prepass::PackStatusText());
  rows.emplace_back("Material shaders", material_pack::StatusText());
  rows.emplace_back("Parallax shaders", parallax::StatusText());
  rows.emplace_back("ReShade", menu::LoadedVersion(reshade::internal::get_reshade_module_handle()));
  rows.emplace_back("Dalamud", menu::LoadedVersion(GetModuleHandleW(L"Dalamud.Boot.dll")));
  rows.emplace_back("DLSS", menu::LoadedVersion(GetModuleHandleW(L"nvngx_dlss.dll")));

  ImGui::SeparatorText("Your Setup");
  if (ImGui::BeginTable("info", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg | ImGuiTableFlags_NoSavedSettings)) {
    ImGui::TableSetupColumn("Property", ImGuiTableColumnFlags_WidthStretch, 0.4f);
    ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 0.6f);
    for (const auto& [label, value] : rows) {
      menu::InfoRow(label.c_str(), value);
    }
    ImGui::EndTable();
  }
  if (ImGui::Button("Copy all (for bug reports)")) {
    std::string text;
    for (const auto& [label, value] : rows) {
      text += label + ": " + value + "\n";
    }
    ImGui::SetClipboardText(text.c_str());
  }
  ImGui::Spacing();
  presets::DrawHotkeys(runtime);
}

}  // namespace info_page
