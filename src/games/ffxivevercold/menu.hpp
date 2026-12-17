/*
 * Copyright (C) 2024 Carlos Lopez
 * SPDX-License-Identifier: MIT
 */

// Settings menu: pages (one button per page), a search over all settings and an info page.
// Layout after Rat's Endfield mod menu (github.com/ItsTheSewerRat/renodx, endfield-unified,
// src/games/endfield/menu.hpp, MIT). The controls stay RenoDX's own (settings::OnRegisterOverlay),
// so presets, Simple/Advanced, per setting reset and the config keep working unchanged: the menu
// only decides which settings are visible and draws flat section headings instead of tree nodes.

#pragma once

#include <Windows.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstring>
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

inline constexpr Page kPages[] = {
    {"Info", "Your setup at a glance (click a value to copy it), links and credits.", 0xA6B1C2},
    {"HDR & Color", "Tone mapping, brightness, color grading and the output format.", 0xF2C14E},
    {"Effects", "Vignette, sharpening, film grain, letterbox, bloom, motion blur and characters.", 0xE63946},
    {"Lighting", "Ambient occlusion, sky occlusion, global illumination and the experimental lighting.", 0x4EA8DE},
    {"Performance", "GPU and CPU time of the mod's passes, measured while this page is open.", 0x7BD389},
};
inline constexpr int PERFORMANCE_PAGE = 4;
inline constexpr int kPageCount = static_cast<int>(std::size(kPages));

static int page = 1;
// Last time (GetTickCount64) a text field of the menu had the keyboard: hotkeys stay quiet while typing.
static uint64_t text_input_tick = 0u;
static bool drawing_header = false;
static char search[128] = {};

// Extra content at the top of the info page (runtime info, drawn by the addon).
static void (*draw_info)(reshade::api::effect_runtime* runtime) = nullptr;
// Content of the performance page (performance.hpp).
static void (*draw_performance)(reshade::api::effect_runtime* runtime) = nullptr;
// Marker on the info page button: 0 none, 1 yellow dot with "!" (a question waits there), 2 green dot (news).
static int (*info_badge)() = nullptr;
// Around the drawing of the page's settings only (no presets can load there): for options a slider
// hides in some modes without its value range shrinking for presets and resets (user_settings.hpp,
// tone mapper labels).
static void (*before_page_draw)() = nullptr;
static void (*after_page_draw)() = nullptr;

// File version of a loaded module from its version resource (no version.lib needed).
inline std::string LoadedVersion(HMODULE module) {
  if (module == nullptr) return "Not loaded";
  const auto resource = FindResourceW(module, MAKEINTRESOURCEW(VS_VERSION_INFO), MAKEINTRESOURCEW(16));
  if (resource == nullptr) return "Loaded";
  const auto size = SizeofResource(module, resource);
  const auto* bytes = static_cast<const unsigned char*>(LockResource(LoadResource(module, resource)));
  constexpr wchar_t kKey[] = L"VS_VERSION_INFO";
  constexpr size_t kOffset = (6 + sizeof(kKey) + 3) & ~size_t(3);
  if (bytes == nullptr || size < kOffset + sizeof(VS_FIXEDFILEINFO)
      || std::memcmp(bytes + 6, kKey, sizeof(kKey)) != 0) return "Loaded";
  VS_FIXEDFILEINFO version;
  std::memcpy(&version, bytes + kOffset, sizeof(version));
  if (version.dwSignature != VS_FFI_SIGNATURE) return "Loaded";
  return std::to_string(HIWORD(version.dwFileVersionMS)) + "." + std::to_string(LOWORD(version.dwFileVersionMS))
         + "." + std::to_string(HIWORD(version.dwFileVersionLS)) + "."
         + std::to_string(LOWORD(version.dwFileVersionLS));
}

// One row of a two column table; clicking copies the value.
inline void InfoRow(const char* label, const std::string& value) {
  static std::string copied_value;
  static double copied_until = 0.;
  ImGui::TableNextRow();
  for (const char* text : {label, value.c_str()}) {
    ImGui::TableNextColumn();
    ImGui::TextWrapped("%s", text);
    if (ImGui::IsItemHovered()) {
      ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
      if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
        ImGui::SetClipboardText(value.c_str());
        copied_value = value;
        copied_until = ImGui::GetTime() + 1.5;
      }
      ImGui::SetTooltip("%s", copied_value == value && ImGui::GetTime() < copied_until ? "Copied" : "Click to copy");
    }
  }
}

// Wraps every setting's visibility (page or search; the Settings Mode only in the header) and
// replaces sections by flat headings. Call once, after the settings list is complete.
inline void Configure(renodx::utils::settings::Settings* settings) {
  using renodx::utils::settings::Setting;
  using renodx::utils::settings::SettingValueType;

  for (auto* setting : *settings) {
    int setting_page = 0;  // Options (reset, links), About
    if (setting->section == "Tone Mapping" || setting->section == "Color Grading"
        || setting->section == "Display Output") {
      setting_page = 1;
    } else if (setting->section == "Effects" || setting->section == "Bloom" || setting->section == "Fog" || setting->section == "Motion Blur"
               || setting->section == "Characters") {
      setting_page = 2;
    } else if (setting->section == "Ambient Occlusion" || setting->section == "Lighting (Experimental)"
               || setting->section == "Global Illumination" || setting->section == "Screen Space Reflections") {
      setting_page = 3;
    }
    setting->is_visible = [setting, section = setting->section, setting_page,
                           visible = std::move(setting->is_visible)]() {
      if (setting->key == "SettingsMode") return drawing_header;
      if (drawing_header) return false;
      if (visible && !visible()) return false;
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
  rows.reserve(settings->size() + 16u);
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
  ImGui::PushID("FFXIVRenoDXMenu");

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
      float style_h = 0.f, style_s = 0.f, style_v = 0.f;
      ImGui::ColorConvertRGBtoHSV(result.x, result.y, result.z, style_h, style_s, style_v);
      float h = 0.f, s = 0.f, v = 0.f;
      ImGui::ColorConvertRGBtoHSV(((color >> 16) & 0xFF) / 255.f, ((color >> 8) & 0xFF) / 255.f,
                                  (color & 0xFF) / 255.f, h, s, v);
      ImGui::ColorConvertHSVtoRGB(h, std::max(style_s, s * 0.6f), style_v, result.x, result.y, result.z);
      return result;
    };
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.f);
    const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
    // Marker on the info button: a filled circle right of the label, with room reserved for it.
    const int badge = (info_badge != nullptr) ? info_badge() : 0;
    const float badge_radius = ImGui::GetFrameHeight() * 0.32f;
    float widths[kPageCount] = {};
    float total = spacing * (kPageCount - 1);
    for (int index = 0; index < kPageCount; ++index) {
      widths[index] = ImGui::CalcTextSize(kPages[index].name).x + ImGui::GetStyle().FramePadding.x * 2.f;
      if (index == 0 && badge != 0) {
        widths[index] += (spacing * 2.f + badge_radius * 2.f + 2.f) * 2.f;  // both sides: the label stays centered
      }
      total += widths[index];
    }
    const float extra = std::max(0.f, ImGui::GetContentRegionAvail().x - total) / kPageCount;
    for (int index = 0; index < kPageCount; ++index) {
      if (index != 0) ImGui::SameLine(0.f, spacing);
      const uint32_t color = kPages[index].color;
      ImGui::PushStyleColor(ImGuiCol_Button, tint((page == index ? ImGuiCol_TabSelected : ImGuiCol_Tab), color));
      ImGui::PushStyleColor(ImGuiCol_ButtonHovered, tint(ImGuiCol_TabHovered, color));
      ImGui::PushStyleColor(ImGuiCol_ButtonActive, tint(ImGuiCol_TabSelected, color));
      if (ImGui::Button(kPages[index].name, ImVec2(widths[index] + extra, ImGui::GetFrameHeight()))) {
        page = index;
      }
      ImGui::PopStyleColor(3);
      if (index == 0 && badge != 0) {
        // Dark rim for the light buttons; the "!" is drawn as shapes (the font has no bold weight).
        const ImVec2 min = ImGui::GetItemRectMin();
        const ImVec2 max = ImGui::GetItemRectMax();
        const float label_end = (min.x + max.x + ImGui::CalcTextSize(kPages[index].name).x) * 0.5f;
        const ImVec2 center(std::min(label_end + spacing * 2.f + badge_radius, max.x - badge_radius - 2.f), (min.y + max.y) * 0.5f);
        auto* draw_list = ImGui::GetWindowDrawList();
        const ImU32 fill = (badge == 1 ? IM_COL32(255, 200, 0, 255) : IM_COL32(60, 210, 90, 255));
        draw_list->AddCircleFilled(center, badge_radius, fill);
        draw_list->AddCircle(center, badge_radius, IM_COL32(0, 0, 0, 200), 0, 1.5f);
        if (badge == 1) {
          const ImU32 mark = IM_COL32(30, 30, 30, 255);
          const float half_width = badge_radius * 0.15f;
          draw_list->AddRectFilled(ImVec2(center.x - half_width, center.y - badge_radius * 0.62f),
                                   ImVec2(center.x + half_width, center.y + badge_radius * 0.18f), mark, half_width);
          draw_list->AddCircleFilled(ImVec2(center.x, center.y + badge_radius * 0.48f), half_width * 1.2f, mark);
        }
      }
    }
    ImGui::PopStyleVar();
    ImGui::TextWrapped("%s", kPages[page].description);
  } else if (ImGui::SmallButton("Clear search")) {
    search[0] = '\0';
  }
  ImGui::Spacing();

  if (page == 0 && search[0] == '\0' && draw_info != nullptr) {
    draw_info(runtime);
  }
  if (page == PERFORMANCE_PAGE && search[0] == '\0' && draw_performance != nullptr) {
    draw_performance(runtime);
  }

  // The settings of the page (or the search hits), without the preset row.
  const bool use_presets = renodx::utils::settings::use_presets;
  renodx::utils::settings::use_presets = false;
  if (before_page_draw != nullptr) before_page_draw();
  renodx::utils::settings::OnRegisterOverlay(runtime);
  if (after_page_draw != nullptr) after_page_draw();
  renodx::utils::settings::use_presets = use_presets;

  if (ImGui::GetIO().WantTextInput) {
    text_input_tick = GetTickCount64();
  }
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
