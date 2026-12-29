/*
 * Presets: the active preset stored at each change (restored at start with Remember Last Preset),
 * and the preset hotkeys (bound on the menu's Info page, checked every frame).
 */

#pragma once

#include <Windows.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>

#include <deps/imgui/imgui.h>
#include <include/reshade.hpp>

#include "../../../utils/settings.hpp"
#include "./menu.hpp"
#include "../user_settings.hpp"

namespace presets {

// RenoDX always starts on preset 1; the active preset is stored and, with Remember Last Preset
// (global setting, off by default like other RenoDX mods), restored at the next start.
inline void OnPresetChanged() {
  user_settings::ApplyDerivedSettings();
  reshade::set_config_value(nullptr, renodx::utils::settings::global_name.c_str(), "SelectedPreset",
                            renodx::utils::settings::preset_index);
}

// Preset hotkeys (global, unbound by default): one key per preset (Off, 1, 2, 3), optionally with
// Ctrl / Shift / Alt. Stored as virtual key | 0x100 Ctrl | 0x200 Shift | 0x400 Alt in the renodx
// config section (PresetHotkey0..3). Bound on the Info page; checked every frame, also with the
// overlay closed, but not while a text field of the overlay has the keyboard.
inline constexpr uint32_t kHotkeyCtrl = 0x100u;
inline constexpr uint32_t kHotkeyShift = 0x200u;
inline constexpr uint32_t kHotkeyAlt = 0x400u;
inline std::array<uint32_t, 4> preset_hotkeys = {};
inline int hotkey_capture = -1;              // preset whose key is being set, -1 = none
inline uint64_t hotkey_capture_tick = 0u;    // last frame the capture was drawn: left the page, closed: cancelled
inline bool hotkey_capture_done = false;     // the key just bound must not also switch presets

inline std::string HotkeyName(uint32_t hotkey) {
  if (hotkey == 0u) return "None";
  std::string name;
  if ((hotkey & kHotkeyCtrl) != 0u) name += "Ctrl + ";
  if ((hotkey & kHotkeyShift) != 0u) name += "Shift + ";
  if ((hotkey & kHotkeyAlt) != 0u) name += "Alt + ";
  const UINT key = hotkey & 0xFFu;
  LONG scan_code = static_cast<LONG>(MapVirtualKeyW(key, MAPVK_VK_TO_VSC)) << 16;
  // Keys of the extended block (arrows, Insert ... Page Down, numpad divide) need the extended bit.
  if ((key >= VK_PRIOR && key <= VK_DOWN) || key == VK_INSERT || key == VK_DELETE || key == VK_DIVIDE) {
    scan_code |= 1 << 24;
  }
  // Wide name converted to UTF-8 for ImGui (the ANSI one breaks keys like Ä on German layouts).
  std::array<wchar_t, 64> key_name = {};
  std::array<char, 256> utf8 = {};
  if (GetKeyNameTextW(scan_code, key_name.data(), static_cast<int>(key_name.size())) > 0
      && WideCharToMultiByte(CP_UTF8, 0, key_name.data(), -1, utf8.data(), static_cast<int>(utf8.size()), nullptr, nullptr) > 0) {
    name += utf8.data();
  } else {
    name += "Key " + std::to_string(key);
  }
  return name;
}

inline void SwitchPreset(int preset) {
  if (preset == renodx::utils::settings::preset_index) return;
  renodx::utils::settings::preset_index = preset;
  if (preset == 0) {
    user_settings::OnPresetOff();
  } else {
    renodx::utils::settings::LoadSettings(renodx::utils::settings::GetCurrentPresetName());
  }
  OnPresetChanged();
}

inline uint32_t HeldModifiers(reshade::api::effect_runtime* runtime) {
  return (runtime->is_key_down(VK_CONTROL) ? kHotkeyCtrl : 0u) | (runtime->is_key_down(VK_SHIFT) ? kHotkeyShift : 0u)
         | (runtime->is_key_down(VK_MENU) ? kHotkeyAlt : 0u);
}

inline void OnReShadePresent(reshade::api::effect_runtime* runtime) {
  if (hotkey_capture >= 0 && GetTickCount64() - hotkey_capture_tick > 200u) hotkey_capture = -1;
  if (hotkey_capture_done) {
    hotkey_capture_done = false;
    return;
  }
  if (hotkey_capture >= 0 || GetTickCount64() - menu::text_input_tick < 200u) return;
  const uint32_t modifiers = HeldModifiers(runtime);
  for (int preset = 0; preset < static_cast<int>(preset_hotkeys.size()); ++preset) {
    const uint32_t hotkey = preset_hotkeys[preset];
    if (hotkey != 0u && (hotkey & ~0xFFu) == modifiers && runtime->is_key_pressed(hotkey & 0xFFu)) {
      SwitchPreset(preset);
      return;
    }
  }
}

// Text fields anywhere in the ReShade overlay (its own search, other add-ons) keep the hotkeys quiet.
inline void OnReShadeOverlay(reshade::api::effect_runtime*) {
  if (ImGui::GetIO().WantTextInput) menu::text_input_tick = GetTickCount64();
}

inline void DrawHotkeys(reshade::api::effect_runtime* runtime) {
  ImGui::SeparatorText("Preset Hotkeys");
  hotkey_capture_tick = GetTickCount64();
  if (hotkey_capture >= 0) {
    // First key pressed that isn't a modifier or a mouse button. Escape cancels (ReShade also closes
    // its overlay on Escape, so the Cancel button is the way to stay in the menu).
    for (uint32_t key = 0x08u; key <= 0xFEu; ++key) {
      if ((key >= VK_SHIFT && key <= VK_MENU) || (key >= VK_LSHIFT && key <= VK_RMENU) || key == VK_LWIN || key == VK_RWIN) {
        continue;
      }
      if (!runtime->is_key_pressed(key)) continue;
      if (key != VK_ESCAPE) {
        preset_hotkeys[hotkey_capture] = key | HeldModifiers(runtime);
        reshade::set_config_value(nullptr, renodx::utils::settings::global_name.c_str(),
                                  ("PresetHotkey" + std::to_string(hotkey_capture)).c_str(), preset_hotkeys[hotkey_capture]);
      }
      hotkey_capture = -1;
      hotkey_capture_done = true;
      break;
    }
  }
  const ImGuiStyle& style = ImGui::GetStyle();
  // Room for the Cancel / Clear button right of the key.
  const float action_width = ImGui::CalcTextSize("Cancel").x + (style.FramePadding.x * 2.f) + style.ItemSpacing.x;
  static constexpr std::array<const char*, 4> kPresetNames = {"Off", "Preset 1", "Preset 2", "Preset 3"};
  for (int preset = 0; preset < static_cast<int>(preset_hotkeys.size()); ++preset) {
    ImGui::PushID(preset);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(kPresetNames[preset]);
    ImGui::SameLine(ImGui::GetFontSize() * 6.f);
    const bool capturing = hotkey_capture == preset;
    if (ImGui::Button((capturing ? "Press a key..." : HotkeyName(preset_hotkeys[preset]).c_str()),
                      ImVec2(std::clamp(ImGui::GetContentRegionAvail().x - action_width, ImGui::GetFontSize() * 5.f,
                                        ImGui::GetFontSize() * 14.f),
                             0.f))) {
      hotkey_capture = capturing ? -1 : preset;
    }
    if (ImGui::IsItemHovered()) {
      // With the key's name: a narrow page cuts long ones off.
      ImGui::SetTooltip("%s\n"
                        "Click, then press a key (Ctrl, Shift and Alt can be held with it).\n"
                        "The game sees the key too: prefer combinations like Ctrl + F1.",
                        HotkeyName(preset_hotkeys[preset]).c_str());
    }
    if (capturing) {
      ImGui::SameLine();
      if (ImGui::Button("Cancel")) hotkey_capture = -1;
    } else if (preset_hotkeys[preset] != 0u) {
      ImGui::SameLine();
      if (ImGui::Button("Clear")) {
        preset_hotkeys[preset] = 0u;
        reshade::set_config_value(nullptr, renodx::utils::settings::global_name.c_str(),
                                  ("PresetHotkey" + std::to_string(preset)).c_str(), 0u);
      }
    }
    ImGui::PopID();
  }
  ImGui::Spacing();
}

// After renodx::utils::settings::Use loaded the settings: restores the last preset (Remember Last
// Preset), applies the derived settings and loads and registers the hotkeys.
inline void Use(DWORD fdw_reason) {
  if (fdw_reason == DLL_PROCESS_ATTACH && user_settings::remember_preset != 0.f) {
    int selected_preset = 1;
    reshade::get_config_value(nullptr, renodx::utils::settings::global_name.c_str(), "SelectedPreset", selected_preset);
    renodx::utils::settings::preset_index = std::clamp(selected_preset, 0, 3);
    if (renodx::utils::settings::preset_index == 0) {
      user_settings::OnPresetOff();
    } else if (renodx::utils::settings::preset_index != 1) {
      renodx::utils::settings::LoadSettings(renodx::utils::settings::GetCurrentPresetName());
    }
  } else if (fdw_reason == DLL_PROCESS_ATTACH) {
    // Off: the game starts on preset 1; stored as well, so turning the option on later doesn't
    // bring back a preset from an older session.
    reshade::set_config_value(nullptr, renodx::utils::settings::global_name.c_str(), "SelectedPreset",
                              renodx::utils::settings::preset_index);
  }
  if (fdw_reason == DLL_PROCESS_ATTACH) {
    user_settings::ApplyDerivedSettings();
    for (size_t preset = 0; preset < preset_hotkeys.size(); ++preset) {
      reshade::get_config_value(nullptr, renodx::utils::settings::global_name.c_str(),
                                ("PresetHotkey" + std::to_string(preset)).c_str(), preset_hotkeys[preset]);
    }
    reshade::register_event<reshade::addon_event::reshade_present>(OnReShadePresent);
    reshade::register_event<reshade::addon_event::reshade_overlay>(OnReShadeOverlay);
  } else if (fdw_reason == DLL_PROCESS_DETACH) {
    reshade::unregister_event<reshade::addon_event::reshade_present>(OnReShadePresent);
    reshade::unregister_event<reshade::addon_event::reshade_overlay>(OnReShadeOverlay);
  }
}

}  // namespace presets
