/*
 * Copyright (C) 2026 ELITExTB
 * SPDX-License-Identifier: MIT
 */

#define ImTextureID ImU64

#define DEBUG_LEVEL_0

#include <deps/imgui/imgui.h>
#include <include/reshade.hpp>

#include <embed/shaders.h>

#include "../../mods/shader.hpp"
#include "../../utils/date.hpp"
#include "../../utils/platform.hpp"
#include "../../utils/settings.hpp"
#include "../../utils/swapchain.hpp"
#include "./menu.hpp"
#include "./shared.h"

namespace {

renodx::mods::shader::CustomShaders custom_shaders = {__ALL_CUSTOM_SHADERS};

ShaderInjectData shader_injection;

bool IsColorGradeActive() {
  return shader_injection.tone_map_type == 3.f;
}

renodx::utils::settings::Setting* peak_setting = new renodx::utils::settings::Setting{
    .key = "ToneMapPeakNits",
    .binding = &shader_injection.peak_white_nits,
    .default_value = 1000.f,
    .can_reset = false,
    .label = "Peak Brightness",
    .section = "Tone Mapping",
    .tooltip = "Peak brightness of the display in nits (detected from Windows when available).",
    .min = 48.f,
    .max = 4000.f,
    .is_enabled = []() { return shader_injection.tone_map_type != 1.f; },
};

renodx::utils::settings::Settings settings = {
    new renodx::utils::settings::Setting{
        .key = "ToneMapType",
        .binding = &shader_injection.tone_map_type,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 3.f,
        .can_reset = true,
        .label = "Tone Mapper",
        .section = "Tone Mapping",
        .tooltip = "Vanilla: the game's own output (172 nits game white, its HUD brightness) at Peak Brightness.\n"
                   "None: no tone mapping, highlights clip at the display.\n"
                   "Vanilla+: the game's per channel roll-off with Game and UI Brightness, without its black crush.\n"
                   "PsychoV: ShortFuse's perceptual tone mapper (hue and saturation stay stable in highlights).",
        .labels = {"Vanilla", "None", "Vanilla+", "PsychoV"},
    },
    peak_setting,
    new renodx::utils::settings::Setting{
        .key = "ToneMapGameNits",
        .binding = &shader_injection.diffuse_white_nits,
        .default_value = 203.f,
        .label = "Game Brightness",
        .section = "Tone Mapping",
        .tooltip = "Brightness of the game's white (paper white) in nits. The game uses 172.",
        .min = 48.f,
        .max = 500.f,
        .is_enabled = []() { return shader_injection.tone_map_type >= 1.f; },
    },
    new renodx::utils::settings::Setting{
        .key = "ToneMapUINits",
        .binding = &shader_injection.graphics_white_nits,
        .default_value = 203.f,
        .label = "UI Brightness",
        .section = "Tone Mapping",
        .tooltip = "Brightness of the UI and HUD in nits. Replaces the game's HUD brightness (203 nits x 0.5-2).",
        .min = 48.f,
        .max = 500.f,
        .is_enabled = []() { return shader_injection.tone_map_type >= 1.f; },
    },
    new renodx::utils::settings::Setting{
        .key = "ColorGradeExposure",
        .binding = &shader_injection.tone_map_exposure,
        .default_value = 1.f,
        .label = "Exposure",
        .section = "Color Grading",
        .max = 2.f,
        .format = "%.2f",
        .is_enabled = []() { return shader_injection.tone_map_type >= 1.f; },
    },
    new renodx::utils::settings::Setting{
        .key = "ColorGradeHighlights",
        .binding = &shader_injection.tone_map_highlights,
        .default_value = 50.f,
        .label = "Highlights",
        .section = "Color Grading",
        .max = 100.f,
        .is_enabled = &IsColorGradeActive,
        .parse = [](float value) { return value * 0.02f; },
    },
    new renodx::utils::settings::Setting{
        .key = "ColorGradeShadows",
        .binding = &shader_injection.tone_map_shadows,
        .default_value = 50.f,
        .label = "Shadows",
        .section = "Color Grading",
        .max = 100.f,
        .is_enabled = &IsColorGradeActive,
        .parse = [](float value) { return value * 0.02f; },
    },
    new renodx::utils::settings::Setting{
        .key = "ColorGradeContrast",
        .binding = &shader_injection.tone_map_contrast,
        .default_value = 50.f,
        .label = "Contrast",
        .section = "Color Grading",
        .max = 100.f,
        .is_enabled = &IsColorGradeActive,
        .parse = [](float value) { return value * 0.02f; },
    },
    new renodx::utils::settings::Setting{
        .key = "ColorGradeSaturation",
        .binding = &shader_injection.tone_map_saturation,
        .default_value = 50.f,
        .label = "Saturation",
        .section = "Color Grading",
        .max = 100.f,
        .is_enabled = &IsColorGradeActive,
        .parse = [](float value) { return value * 0.02f; },
    },
    new renodx::utils::settings::Setting{
        .key = "ColorGradeHueShift",
        .binding = &shader_injection.custom_hue_shift,
        .default_value = 100.f,
        .label = "Hue Shift",
        .section = "Color Grading",
        .tooltip = "Color of very bright lights (PsychoV). The game rolls off each color channel on its own,\n"
                   "which turns them yellow and white (a red-orange sun turns yellow).\n"
                   "100 = hue and saturation like Vanilla where the game rolls off, 0 = the light's own color.\n"
                   "Brightness stays PsychoV's; colors below the roll-off are untouched.",
        .max = 100.f,
        .is_enabled = &IsColorGradeActive,
        .parse = [](float value) { return value * 0.01f; },
    },
    new renodx::utils::settings::Setting{
        .key = "AOMode",
        .binding = &shader_injection.custom_ao_mode,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 1.f,
        .label = "AO Mode",
        .section = "Ambient Occlusion",
        .tooltip = "Vanilla: the game's GTAO (2 directions per pixel, noisy).\n"
                   "CORTAO: Daniel Isheden's ray traced screen space AO (16 samples, 16 rays per pixel).\n"
                   "Needs ambient occlusion on in the game's settings.",
        .labels = {"Vanilla", "CORTAO"},
    },
    new renodx::utils::settings::Setting{
        .key = "AOStrength",
        .binding = &shader_injection.custom_ao_strength,
        .default_value = 100.f,
        .label = "AO Strength",
        .section = "Ambient Occlusion",
        .tooltip = "100 = the physical result. The game applies its own strength on top.",
        .max = 200.f,
        .is_enabled = []() { return shader_injection.custom_ao_mode == 1.f; },
        .parse = [](float value) { return value * 0.01f; },
    },
    new renodx::utils::settings::Setting{
        .key = "AORadius",
        .binding = &shader_injection.custom_ao_radius,
        .default_value = 100.f,
        .label = "AO Radius",
        .section = "Ambient Occlusion",
        .tooltip = "Search radius relative to the game's AO radius.",
        .min = 25.f,
        .max = 300.f,
        .is_enabled = []() { return shader_injection.custom_ao_mode == 1.f; },
        .parse = [](float value) { return value * 0.01f; },
    },
    new renodx::utils::settings::Setting{
        .key = "AODebug",
        .binding = &shader_injection.custom_ao_debug,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 0.f,
        .can_reset = false,
        .label = "AO Debug View",
        .section = "Ambient Occlusion",
        .tooltip = "Shows the AO mask (Vanilla or CORTAO) as the ambient light. Direct light and fog are\n"
                   "still added on top.",
        .labels = {"Off", "On"},
    },
    new renodx::utils::settings::Setting{
        .value_type = renodx::utils::settings::SettingValueType::TEXT,
        .label = "- Requires HDR on in game.\n"
                 "- The game builds its color grading LUT only when settings change. If the mod was loaded\n"
                 "  after the game started, change any graphics setting once (or restart the game).\n"
                 "- The game's HUD brightness setting only applies to the Vanilla tone mapper; its HDR peak setting\n"
                 "  is replaced by Peak Brightness.",
        .section = "About",
    },
    new renodx::utils::settings::Setting{
        .value_type = renodx::utils::settings::SettingValueType::TEXT,
        .label = std::string("Build: ") + renodx::utils::date::ISO_DATE_TIME,
        .section = "About",
    },
    new renodx::utils::settings::Setting{
        .value_type = renodx::utils::settings::SettingValueType::BUTTON,
        .label = "RenoDX Discord",
        .section = "Links",
        .group = "button-line-1",
        .tint = 0x5865F2,
        .on_change = []() { renodx::utils::platform::LaunchURL("https://discord.gg/", "Ce9bQHQrSV"); },
    },
    new renodx::utils::settings::Setting{
        .value_type = renodx::utils::settings::SettingValueType::BUTTON,
        .label = "Github",
        .section = "Links",
        .group = "button-line-1",
        .tint = 0x2B3137,
        .on_change = []() { renodx::utils::platform::LaunchURL("https://github.com/clshortfuse/renodx"); },
    },
    new renodx::utils::settings::Setting{
        .value_type = renodx::utils::settings::SettingValueType::BUTTON,
        .label = "ShortFuse's Ko-Fi",
        .section = "Links",
        .group = "button-line-1",
        .tint = 0xFF5A16,
        .on_change = []() { renodx::utils::platform::LaunchURL("https://ko-fi.com/shortfuse"); },
    },
};

void OnPresetOff() {
  renodx::utils::settings::UpdateSettings({
      {"ToneMapType", 0.f},
      {"ToneMapGameNits", 172.f},
      {"ToneMapUINits", 203.f},
      {"ColorGradeExposure", 1.f},
      {"ColorGradeHighlights", 50.f},
      {"ColorGradeShadows", 50.f},
      {"ColorGradeContrast", 50.f},
      {"ColorGradeSaturation", 50.f},
      {"ColorGradeHueShift", 100.f},
      {"AOMode", 0.f},
      {"AODebug", 0.f},
  });
}

bool fired_on_init_swapchain = false;

void OnInitSwapchain(reshade::api::swapchain* swapchain, bool resize) {
  if (fired_on_init_swapchain) return;
  // The game creates an SDR swap chain first and switches to HDR10 later: wait for the HDR one.
  auto peak = renodx::utils::swapchain::GetPeakNits(swapchain);
  if (!peak.has_value()) return;
  fired_on_init_swapchain = true;
  peak_setting->default_value = peak.value();
  peak_setting->can_reset = true;
}

bool initialized = false;

}  // namespace

// NOLINTBEGIN(readability-identifier-naming)

extern "C" __declspec(dllexport) constexpr const char* NAME = "RenoDX";
extern "C" __declspec(dllexport) constexpr const char* DESCRIPTION = "RenoDX for Where Winds Meet";

// NOLINTEND(readability-identifier-naming)

BOOL APIENTRY DllMain(HMODULE h_module, DWORD fdw_reason, LPVOID lpv_reserved) {
  switch (fdw_reason) {
    case DLL_PROCESS_ATTACH:
      if (!reshade::register_addon(h_module)) return FALSE;

      reshade::register_event<reshade::addon_event::init_swapchain>(OnInitSwapchain);

      renodx::mods::shader::on_init_pipeline_layout = [](reshade::api::device* device, auto, auto) {
        return device->get_api() == reshade::api::device_api::d3d12;  // So overlays don't kill the game
      };

      if (!initialized) {
        renodx::mods::shader::force_pipeline_cloning = true;
        renodx::mods::shader::expected_constant_buffer_index = 13;
        renodx::mods::shader::expected_constant_buffer_space = 50;
        // The game's root signature already has root constants (b6); without this the injection is skipped.
        renodx::mods::shader::allow_multiple_push_constants = true;

        menu::Configure(&settings);
        initialized = true;
      }

      break;
    case DLL_PROCESS_DETACH:
      reshade::unregister_event<reshade::addon_event::init_swapchain>(OnInitSwapchain);
      reshade::unregister_addon(h_module);
      break;
  }

  renodx::utils::settings::Use(fdw_reason, &settings, &OnPresetOff);
  menu::Use(fdw_reason);
  renodx::mods::shader::Use(fdw_reason, custom_shaders, &shader_injection);

  return TRUE;
}
