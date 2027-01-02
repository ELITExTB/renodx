/*
 * Copyright (C) 2024 Carlos Lopez
 * SPDX-License-Identifier: MIT
 */

// Settings menu: pages (a list of tabs on the left), a search over all settings and an info page.
// More tabs only make the list longer, not the window wider: the game stays visible next to it.
// Search, info table and the overlay wrapping after Rat's Endfield mod menu (github.com/ItsTheSewerRat/renodx,
// endfield-unified, src/games/endfield/menu.hpp, MIT). The controls stay RenoDX's own (settings::OnRegisterOverlay),
// so presets, Simple/Advanced, per setting reset and the config keep working unchanged: the menu
// only decides which settings are visible and draws flat section headings instead of tree nodes.

#pragma once

#include <Windows.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cfloat>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <deps/imgui/imgui.h>
#include <include/reshade.hpp>

#include "../../../utils/settings.hpp"

namespace menu {

struct Page {
  const char* name;
  const char* description;
  std::array<std::string_view, 5> sections;  // the settings' sections shown on the page
};

// Sections listed nowhere (Options, About) are on the first page.
inline constexpr Page kPages[] = {
    {.name = "Info", .description = "Your setup at a glance, preset hotkeys, links and credits."},
    {.name = "Image",
     .description = "Tone mapping, brightness, color grading and the output format.",
     .sections = {"Tone Mapping", "Color Grading", "Display Output"}},
    {.name = "AO & Sky",
     .description = "Ambient occlusion and sky occlusion.",
     .sections = {"Ambient Occlusion"}},
    {.name = "Global Illum.",
     .description = "Global illumination: light bounced off nearby surfaces.",
     .sections = {"Global Illumination"}},
    {.name = "Reflections",
     .description = "Screen space reflections and water.",
     .sections = {"Screen Space Reflections", "Water"}},
    {.name = "Weather",
     .description = "Fog, rain, rain puddles and snow cover (experimental).",
     .sections = {"Fog", "Rain Puddles (Experimental)", "Rain and Snowfall (Experimental)",
                  "Snow Cover (Experimental)", "Puddles and Snow (Experimental)"}},
    {.name = "Lights",
     .description = "Diffuse and specular shading, contact shadows, light shafts, parallax mapping (experimental).",
     .sections = {"Lighting (Experimental)", "Contact Shadows", "Light Shafts", "Parallax Mapping (Experimental)"}},
    {.name = "Bloom", .description = "Bloom type, strength and glare.", .sections = {"Bloom"}},
    {.name = "Blur",
     .description = "Depth of field (cutscenes, group pose), camera and object motion blur.",
     .sections = {"Depth of Field", "Motion Blur"}},
    {.name = "Miscellaneous",
     .description = "Vignette, sharpening, film grain, letterbox and reactive pupils.",
     .sections = {"Effects", "Characters"}},
    {.name = "Performance",
     .description = "GPU and CPU time of the mod's passes, measured while this page is open."},
};
inline constexpr int kPageCount = static_cast<int>(std::size(kPages));
inline constexpr int PERFORMANCE_PAGE = kPageCount - 1;
static_assert(std::string_view(kPages[PERFORMANCE_PAGE].name) == "Performance");

static int page = 1;
// Last time (GetTickCount64) a text field of the menu had the keyboard: hotkeys stay quiet while typing.
static uint64_t text_input_tick = 0u;
static bool drawing_header = false;
static char search[128] = {};
// Labels right of the sliders per page: the sliders leave room for the widest one.
static std::array<std::vector<std::string>, kPageCount> slider_labels;

// Extra content at the top of the info page (runtime info, drawn by the addon).
static void (*draw_info)(reshade::api::effect_runtime* runtime) = nullptr;
// Content of the performance page (performance.hpp).
static void (*draw_performance)(reshade::api::effect_runtime* runtime) = nullptr;
// Marker on the Info tab: 0 none, 1 yellow dot with "!" (a question waits there), 2 green dot (news).
static int (*info_badge)() = nullptr;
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
    int setting_page = 0;
    for (int index = 0; index < kPageCount && !setting->section.empty(); ++index) {
      if (std::ranges::find(kPages[index].sections, setting->section) != kPages[index].sections.end()) {
        setting_page = index;
      }
    }
    if (setting->SupportsReset()) {
      slider_labels[setting_page].push_back(setting->label);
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

  const ImGuiStyle& style = ImGui::GetStyle();

  // Header: presets and the Settings Mode (RenoDX draws the presets before the first setting).
  ImGui::PushItemWidth(-(ImGui::CalcTextSize("Settings Mode").x + style.ItemInnerSpacing.x));
  drawing_header = true;
  renodx::utils::settings::OnRegisterOverlay(runtime);
  drawing_header = false;
  ImGui::PopItemWidth();

  ImGui::Spacing();
  ImGui::SetNextItemWidth(-1.f);
  ImGui::InputTextWithHint("##search", "Search settings...", search, sizeof(search));
  ImGui::Spacing();

  // The tabs and the page scroll on their own; in a very low window the whole menu scrolls instead.
  const float body_height = std::max(ImGui::GetContentRegionAvail().y, ImGui::GetFrameHeightWithSpacing() * 8.f);

  float widest_tab = 0.f;
  for (const auto& entry : kPages) {
    widest_tab = std::max(widest_tab, ImGui::CalcTextSize(entry.name).x);
  }
  static bool tabs_scroll = false;  // from the last frame
  const float tabs_width = widest_tab + ((style.FramePadding.x + style.WindowPadding.x) * 2.f)
                           + (tabs_scroll ? style.ScrollbarSize : 0.f);
  ImGui::BeginChild("##tabs", ImVec2(tabs_width, body_height), ImGuiChildFlags_Borders, ImGuiWindowFlags_None);
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(style.ItemSpacing.x, 1.f));
  ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.f, 0.5f));
  for (int index = 0; index < kPageCount; ++index) {
    const bool selected = page == index && search[0] == '\0';
    ImGui::PushStyleColor(ImGuiCol_Button, (selected ? ImGui::GetStyleColorVec4(ImGuiCol_TabSelected) : ImVec4()));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImGui::GetStyleColorVec4(ImGuiCol_TabHovered));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImGui::GetStyleColorVec4(ImGuiCol_TabSelected));
    if (ImGui::Button(kPages[index].name, ImVec2(-FLT_MIN, 0.f))) {
      page = index;
      search[0] = '\0';
    }
    ImGui::PopStyleColor(3);
    ImGui::SetItemTooltip("%s", kPages[index].description);

    const int badge = ((index == 0 && info_badge != nullptr) ? info_badge() : 0);
    if (badge != 0) {
      // Dark rim for light themes; the "!" is drawn as shapes (the font has no bold weight).
      const float badge_radius = ImGui::GetFrameHeight() * 0.32f;
      const ImVec2 min = ImGui::GetItemRectMin();
      const ImVec2 max = ImGui::GetItemRectMax();
      const ImVec2 center(max.x - style.FramePadding.x - badge_radius, (min.y + max.y) * 0.5f);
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
  ImGui::PopStyleVar(2);
  tabs_scroll = ImGui::GetScrollMaxY() > 0.f;
  ImGui::EndChild();
  ImGui::SameLine();

  // One child window per page: each keeps its own scroll position.
  const bool searching = search[0] != '\0';
  ImGui::PushID(searching ? kPageCount : page);
  ImGui::BeginChild("##page", ImVec2(0.f, body_height), ImGuiChildFlags_None, ImGuiWindowFlags_None);
  ImGui::PushTextWrapPos(0.f);
  float widest_label = 0.f;
  for (int index = 0; index < kPageCount; ++index) {
    if (!searching && index != page) continue;
    for (const auto& label : slider_labels[index]) {
      widest_label = std::max(widest_label, ImGui::CalcTextSize(label.c_str(), nullptr, true).x);
    }
  }
  // Right of a slider: its label and the reset button.
  const float slider_room = ImGui::GetContentRegionAvail().x - widest_label - style.ItemInnerSpacing.x
                            - style.ItemSpacing.x - ImGui::GetFrameHeight();
  ImGui::PushItemWidth(std::clamp(slider_room, ImGui::GetFontSize() * 5.f, ImGui::GetFontSize() * 20.f));

  bool clear_search = false;  // after the page: the search decides which settings it shows
  if (searching) {
    clear_search = ImGui::SmallButton("Clear search");
  } else if (page == 0 && draw_info != nullptr) {
    draw_info(runtime);
  } else if (page == PERFORMANCE_PAGE && draw_performance != nullptr) {
    draw_performance(runtime);
  }

  // The settings of the page (or the search hits), without the preset row.
  const bool use_presets = renodx::utils::settings::use_presets;
  renodx::utils::settings::use_presets = false;
  renodx::utils::settings::OnRegisterOverlay(runtime);
  renodx::utils::settings::use_presets = use_presets;
  ImGui::PopItemWidth();
  ImGui::PopTextWrapPos();
  ImGui::EndChild();
  ImGui::PopID();
  if (clear_search) {
    search[0] = '\0';
  }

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
