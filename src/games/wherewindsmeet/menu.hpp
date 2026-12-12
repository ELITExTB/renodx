/*
 * Copyright (C) 2024 Carlos Lopez
 * SPDX-License-Identifier: MIT
 */

// Settings menu: pages (one button per page) and a search over all settings. Taken from the FFXIV
// mod (ELITExTB/renodx, ffxiv-modernize), whose layout follows Rat's Endfield mod menu
// (github.com/ItsTheSewerRat/renodx, endfield-unified, src/games/endfield/menu.hpp, MIT). The controls
// stay RenoDX's own (settings::OnRegisterOverlay), so presets, Simple/Advanced, per setting reset and
// the config keep working unchanged: the menu only decides which settings are visible and draws flat
// section headings instead of tree nodes.

#pragma once

#include <Windows.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

#include <deps/imgui/imgui.h>
#include <include/reshade.hpp>

#include "../../utils/settings.hpp"

namespace menu {

struct Page {
  const char* name;
  const char* description;
  uint32_t color;
};

inline constexpr Page PAGES[] = {
    {"Info", "Requirements, links and credits.", 0xA6B1C2},
    {"HDR & Color", "Tone mapping, brightness and color grading.", 0xF2C14E},
    {"Lighting", "Ambient occlusion.", 0x4EA8DE},
};
inline constexpr int PAGE_COUNT = static_cast<int>(std::size(PAGES));

static int page = 1;
static bool drawing_header = false;
static char search[128] = {};

// Wraps every setting's visibility (page or search; the Settings Mode only in the header) and
// replaces sections by flat headings. Call once, after the settings list is complete.
inline void Configure(renodx::utils::settings::Settings* settings) {
  using renodx::utils::settings::Setting;
  using renodx::utils::settings::SettingValueType;

  for (auto* setting : *settings) {
    int setting_page = 0;  // About, Links
    if (setting->section == "Tone Mapping" || setting->section == "Color Grading") {
      setting_page = 1;
    } else if (setting->section == "Ambient Occlusion") {
      setting_page = 2;
    }
    setting->is_visible = [setting, section = setting->section, setting_page,
                           visible = std::move(setting->is_visible)]() {
      if (visible && !visible()) return false;
      if (setting->key == "SettingsMode") return drawing_header;
      if (drawing_header) return false;
      if (search[0] == '\0') return page == setting_page;
      const std::string text = setting->label + " " + section + " " + setting->tooltip + " " + setting->key;
      const std::string_view needle = search;
      return std::search(text.begin(), text.end(), needle.begin(), needle.end(), [](unsigned char a, unsigned char b) {
               return std::tolower(a) == std::tolower(b);
             })
             != text.end();
    };
  }

  renodx::utils::settings::Settings rows;
  rows.reserve(settings->size() + 8u);
  for (size_t first = 0; first < settings->size();) {
    const std::string section = (*settings)[first]->section;
    size_t end = first + 1;
    while (end < settings->size() && (*settings)[end]->section == section) {
      ++end;
    }
    const renodx::utils::settings::Settings members(settings->begin() + first, settings->begin() + end);
    if (!section.empty()) {
      auto* heading = new Setting{
          .value_type = SettingValueType::CUSTOM,
          .can_reset = false,
          .label = section,
          .on_draw = [section]() {
            ImGui::SeparatorText(section.c_str());
            return false;
          },
      };
      heading->is_sticky = members.front()->is_sticky;
      heading->is_visible = [members]() {
        return std::ranges::any_of(members, [](const Setting* member) {
          return !member->is_visible || member->is_visible();
        });
      };
      rows.push_back(heading);
    }
    for (auto* member : members) {
      member->section.clear();
      rows.push_back(member);
    }
    first = end;
  }
  *settings = std::move(rows);
}

inline void Draw(reshade::api::effect_runtime* runtime) {
  ImGui::PushID("WWMRenoDXMenu");

  // Header: presets and the Settings Mode (RenoDX draws the presets before the first setting).
  drawing_header = true;
  renodx::utils::settings::OnRegisterOverlay(runtime);
  drawing_header = false;

  ImGui::Spacing();
  ImGui::SetNextItemWidth(-1.f);
  ImGui::InputTextWithHint("##search", "Search settings...", search, sizeof(search));

  if (search[0] == '\0') {
    // Page buttons tinted with the page color (hue from the color, saturation and value from the style).
    auto tint = [](ImGuiCol style, uint32_t color) {
      ImVec4 result = ImGui::GetStyleColorVec4(style);
      float style_h = 0.f;
      float style_s = 0.f;
      float style_v = 0.f;
      ImGui::ColorConvertRGBtoHSV(result.x, result.y, result.z, style_h, style_s, style_v);
      float h = 0.f;
      float s = 0.f;
      float v = 0.f;
      ImGui::ColorConvertRGBtoHSV(((color >> 16) & 0xFF) / 255.f, ((color >> 8) & 0xFF) / 255.f,
                                  (color & 0xFF) / 255.f, h, s, v);
      ImGui::ColorConvertHSVtoRGB(h, std::max(style_s, s * 0.6f), style_v, result.x, result.y, result.z);
      return result;
    };
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.f);
    const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
    float widths[PAGE_COUNT] = {};
    float total = spacing * (PAGE_COUNT - 1);
    for (int index = 0; index < PAGE_COUNT; ++index) {
      widths[index] = ImGui::CalcTextSize(PAGES[index].name).x + ImGui::GetStyle().FramePadding.x * 2.f;
      total += widths[index];
    }
    const float extra = std::max(0.f, ImGui::GetContentRegionAvail().x - total) / PAGE_COUNT;
    for (int index = 0; index < PAGE_COUNT; ++index) {
      if (index != 0) {
        ImGui::SameLine(0.f, spacing);
      }
      const uint32_t color = PAGES[index].color;
      ImGui::PushStyleColor(ImGuiCol_Button, tint((page == index ? ImGuiCol_TabSelected : ImGuiCol_Tab), color));
      ImGui::PushStyleColor(ImGuiCol_ButtonHovered, tint(ImGuiCol_TabHovered, color));
      ImGui::PushStyleColor(ImGuiCol_ButtonActive, tint(ImGuiCol_TabSelected, color));
      if (ImGui::Button(PAGES[index].name, ImVec2(widths[index] + extra, ImGui::GetFrameHeight()))) {
        page = index;
      }
      ImGui::PopStyleColor(3);
    }
    ImGui::PopStyleVar();
    ImGui::TextWrapped("%s", PAGES[page].description);
  } else if (ImGui::SmallButton("Clear search")) {
    search[0] = '\0';
  }
  ImGui::Spacing();

  // The settings of the page (or the search hits), without the preset row.
  const bool use_presets = renodx::utils::settings::use_presets;
  renodx::utils::settings::use_presets = false;
  renodx::utils::settings::OnRegisterOverlay(runtime);
  renodx::utils::settings::use_presets = use_presets;

  ImGui::PopID();
}

// Replaces RenoDX's overlay callback (registered by settings::Use) by the menu.
inline void Use(DWORD fdw_reason) {
  const char* title = renodx::utils::settings::overlay_title.c_str();
  if (fdw_reason == DLL_PROCESS_ATTACH) {
    reshade::unregister_overlay(title, renodx::utils::settings::OnRegisterOverlay);
    reshade::register_overlay(title, Draw);
  } else if (fdw_reason == DLL_PROCESS_DETACH) {
    reshade::unregister_overlay(title, Draw);
  }
}

}  // namespace menu
