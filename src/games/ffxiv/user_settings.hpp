/*
 * The mod's settings: the menu's setting list (keys, defaults, tooltips, visibility), the values
 * that aren't shader data (bindings of the features in addon.cpp and the modules), the AO values
 * each AO mode keeps for itself and the settings derived from others (ApplyDerivedSettings, every
 * frame and on changes). OnPresetOff holds the values of the preset "Off" (the game as without the
 * mod, where possible). Setting keys must not change: they are the users' saved values.
 */

#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cfloat>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>

#include <include/reshade.hpp>

#include "../../utils/platform.hpp"
#include "../../utils/settings.hpp"
#include "./ao_full.hpp"
#include "./gi.hpp"
#include "./pupils.hpp"
#include "./scene_capture.hpp"
#include "./scene_finish.hpp"
#include "./shader_injection.hpp"
#include "./sky_occlusion.hpp"
#include "./ssr.hpp"

namespace user_settings {

// Values of settings whose features live in addon.cpp's hooks.
inline float remove_cutscene_letterbox = 0.f;  // Remove Cutscene Letterbox
inline float replace_composite = 0.f;          // A/B of the mod's background composite copy
inline float water_reflections = 1.f;          // Water Reflections (off = vanilla)

inline const float TONE_MAP_TYPE_PSYCHOV = 2.f;
inline const float TONE_MAP_TYPE_RENODRT = 3.f;  // = renodx::draw::TONE_MAP_TYPE_RENO_DRT
inline const float TONE_MAP_TYPE_PRISM = 4.f;

inline bool IsToneMapperActive() { return shader_injection.tone_map_type >= TONE_MAP_TYPE_PSYCHOV; }
inline bool IsRenoDrt() { return shader_injection.tone_map_type == TONE_MAP_TYPE_RENODRT; }
// Highlight Saturation, Blowout, Flare and White Clip are shared by RenoDRT and Prism.
inline bool IsRenoDrtOrPrism() { return IsRenoDrt() || shader_injection.tone_map_type == TONE_MAP_TYPE_PRISM; }

inline renodx::utils::settings::Setting* output_mode_setting = nullptr;
inline renodx::utils::settings::Setting* peak_nits_setting = nullptr;
inline renodx::utils::settings::Setting* tone_map_setting = nullptr;
inline renodx::utils::settings::Setting* game_nits_setting = nullptr;
inline renodx::utils::settings::Setting* ui_nits_setting = nullptr;

inline bool IsHdrDisplay() { return shader_injection.custom_sdr_display == 0.f; }
inline float active_output_mode = 0.f;
inline bool use_hdr10 = false;  // the output mode in use (read once at start: HDR10, else scRGB)

// Simple hides the fine tuning sliders (their values still apply).
inline float settings_mode = 0.f;
inline bool IsAdvancedMode() { return settings_mode != 0.f; }

// AO sliders each mode keeps for itself (Vanilla, GT-VBAO, CORTAO): one setting per mode on the same
// slider, shown only while its mode is active. ApplyDerivedSettings copies the active mode's values
// into the shader data. CORTAO keeps the keys from when the sliders were shared (users' values stay
// with it), GT-VBAO's keys end in "GTVBAO", Vanilla's in "Vanilla". Vanilla has no Quality, Strength
// or Radius sliders: fixed at the game's values (strength and radius 1; Vanilla Full runs the game's
// 6 slices x 3 steps). Resolution: GT-VBAO keeps the old shared key "AOResolution", Vanilla has its
// own (default Half), CORTAO is always full.
struct AoModeValues {
  float quality = 0.f;
  float strength = 0.f;
  float radius = 0.f;
  float resolution = 0.f;
  float sky_occlusion_on = 0.f;
  float sky_occlusion = 0.f;
  float sky_occlusion_range = 0.f;
  float sky_occlusion_quality = 0.f;
};
inline AoModeValues ao_vanilla_values = {.strength = 1.f, .radius = 1.f};
inline AoModeValues ao_gtvbao_values;
inline AoModeValues ao_cortao_values;

// Resolution stays visible (greyed out) with CORTAO, so the sliders below don't jump; its tooltip
// then says why.
inline renodx::utils::settings::Setting* ao_resolution_setting = nullptr;
inline constexpr const char* AO_RESOLUTION_TOOLTIP =
    "Half: in the game's passes (half resolution, as vanilla).\n"
    "Full: the mod's own passes at full resolution (main, denoise, temporal), replaces the game's result.\n"
    "Falls back to half automatically if the game's full res inputs are not found.";
inline constexpr const char* AO_RESOLUTION_CORTAO_TOOLTIP =
    "CORTAO always runs at full resolution. This switch only applies to GT-VBAO.";
inline constexpr const char* AO_RESOLUTION_VANILLA_TOOLTIP =
    "Half: the game's own AO (half resolution, unchanged).\n"
    "Full: the game's XeGTAO at full resolution in the mod's own passes (main, denoise, temporal), needed for\n"
    "Sky Occlusion. Finer detail and the mod's temporal filter, so it looks a little different from Half; costs more.\n"
    "Falls back to half automatically if the game's full res inputs are not found.";

inline AoModeValues& AoValues(float mode) {
  if (mode == ao_full::kModeVanilla) return ao_vanilla_values;
  if (mode == ao_full::kModeGtvbao) return ao_gtvbao_values;
  return ao_cortao_values;
}

// Menu values that reach the shaders combined (the shaders keep their encoding): Diffuse BRDF 4 =
// lights off (debug), point light contact shadows 2 = their mask (debug).
inline float brdf_diffuse = 3.f;
inline float brdf_lights_off = 0.f;
inline float sss_point_lights = 1.f;
inline float sss_point_lights_mask = 0.f;
inline float remember_preset = 0.f;  // global setting: restore the last active preset at start

// Prism only in advanced mode, or while it is selected (so it can be switched away from): the
// labels shrink to 4 only while the menu draws the page's slider (menu::before_page_draw). Outside
// it they keep all 5, since loading a preset limits the value to the last label (a preset with
// Prism, loaded by hotkey in simple mode, would turn into RenoDRT and be saved that way).
inline void HidePrismInSimpleMode() {
  if (!IsAdvancedMode() && tone_map_setting->value_as_int < static_cast<int>(TONE_MAP_TYPE_PRISM)) {
    tone_map_setting->labels.resize(4u);
  }
}
inline void RestorePrismLabel() {
  tone_map_setting->labels.resize(5u, "Prism");
}

// Prism Primaries "Custom": the text of the Copy HLSL button of Jon's Prism Primary Tool, pasted in
// the menu. Only its three matrices are used (the grading lines are the mod's own sliders). Global,
// not per preset; saved as the 27 numbers (the ReShade ini keeps one line per value), and the text
// field shows them again in the tool's format after a restart.
inline constexpr float kPrismPrimariesCustom = 3.f;
inline constexpr const char* kPrismToolUrl = "https://oopydoopy.github.io/Prism-Primary-Tool/";
inline constexpr std::array<const char*, 3> kPrismCustomNames = {"PRISM_INSET", "PRISM_INSET_TO_XYZ", "PRISM_OUTSET"};
inline constexpr std::array<const char*, 3> kPrismCustomKeys = {"PrismCustomInset", "PrismCustomInsetToXyz", "PrismCustomOutset"};
inline std::array<char, 8192> prism_custom_text = {};
inline std::string prism_custom_status;
inline bool prism_custom_ok = false;

inline bool IsPrismSeparator(char c) { return c == ',' || std::isspace(static_cast<unsigned char>(c)) != 0; }

// Reads 9 numbers between text and end (separated by commas or spaces, an "f" suffix allowed);
// returns the position after them, nullptr if there are fewer or one isn't finite (nan, inf,
// overflow). from_chars/to_chars: bounded and independent of the C locale.
inline const char* ParsePrismNumbers(const char* text, const char* end, float* out) {
  for (int i = 0; i < 9; ++i) {
    while (text < end && IsPrismSeparator(*text)) ++text;
    if (text < end && *text == '+') ++text;
    const auto [next, error] = std::from_chars(text, end, out[i]);
    if (error != std::errc{} || !std::isfinite(out[i])) return nullptr;
    text = next;
    if (text < end && (*text == 'f' || *text == 'F')) ++text;
  }
  return text;
}

inline void AppendPrismNumber(std::string* text, float value) {
  std::array<char, 32> number = {};
  const auto result = std::to_chars(number.data(), number.data() + number.size(), value, std::chars_format::general, 9);
  text->append(number.data(), result.ptr);
}

// The braces right after "<name> =", not in a "//" comment; the name must stand alone
// (PRISM_INSET also starts PRISM_INSET_TO_XYZ). A place that doesn't fit is skipped, a later one
// may still.
inline bool ParsePrismMatrix(std::string_view text, std::string_view name, float* out) {
  const char* const text_end = text.data() + text.size();
  auto skip_space = [&text](size_t pos) {
    while (pos < text.size() && std::isspace(static_cast<unsigned char>(text[pos])) != 0) ++pos;
    return pos;
  };
  for (size_t pos = text.find(name); pos != std::string_view::npos; pos = text.find(name, pos + 1)) {
    if (pos > 0 && (std::isalnum(static_cast<unsigned char>(text[pos - 1])) != 0 || text[pos - 1] == '_')) continue;
    const size_t line_start = text.rfind('\n', pos);
    const size_t from = (line_start == std::string_view::npos ? 0u : line_start);
    if (text.substr(from, pos - from).find("//") != std::string_view::npos) continue;
    size_t next = skip_space(pos + name.size());
    if (next >= text.size() || text[next] != '=') continue;
    next = skip_space(next + 1);
    if (next >= text.size() || text[next] != '{') continue;
    const char* end = ParsePrismNumbers(text.data() + next + 1, text_end, out);
    if (end == nullptr) continue;
    while (end < text_end && IsPrismSeparator(*end)) ++end;
    if (end < text_end && *end == '}') return true;
  }
  return false;
}

inline void SetPrismCustom(const std::array<float, 27>& values) {
  static_assert(offsetof(ShaderInjectData, custom_prism_outset_8) - offsetof(ShaderInjectData, custom_prism_inset_0)
                    == 26 * sizeof(float),
                "the 27 custom Prism floats must be contiguous (copied at once)");
  std::memcpy(&shader_injection.custom_prism_inset_0, values.data(), sizeof(values));
  shader_injection.custom_prism_custom_valid = 1.f;
  prism_custom_ok = true;
  prism_custom_status = "Custom primaries active.";
}

// After an edit of the text field: on success the matrices go live and are saved, otherwise the
// last valid ones stay. Each matrix must be invertible (a paste of zeros would turn Prism off).
inline void ReadPrismCustomText() {
  const std::string_view text(prism_custom_text.data());
  prism_custom_ok = false;
  const std::string keep = (shader_injection.custom_prism_custom_valid != 0.f ? ", the last valid primaries stay." : ".");
  if (text.find_first_not_of(" \t\r\n") == std::string_view::npos) {
    prism_custom_status = "Field empty: paste the text of Copy HLSL here" + keep;
    return;
  }
  std::array<float, 27> values = {};
  for (size_t i = 0; i < kPrismCustomNames.size(); ++i) {
    const float* m = &values[i * 9];
    if (!ParsePrismMatrix(text, kPrismCustomNames[i], &values[i * 9])) {
      prism_custom_status = std::string(kPrismCustomNames[i]) + " not found or incomplete" + keep;
      return;
    }
    const float determinant = m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6])
                              + m[2] * (m[3] * m[7] - m[4] * m[6]);
    if (std::abs(determinant) < 1e-6f) {
      prism_custom_status = std::string(kPrismCustomNames[i]) + " can't be inverted (broken paste?)" + keep;
      return;
    }
  }
  SetPrismCustom(values);
  for (size_t i = 0; i < kPrismCustomKeys.size(); ++i) {
    std::string numbers;
    for (int j = 0; j < 9; ++j) {
      if (j > 0) numbers += ' ';
      AppendPrismNumber(&numbers, values[i * 9 + j]);
    }
    reshade::set_config_value(nullptr, renodx::utils::settings::global_name.c_str(), kPrismCustomKeys[i], numbers.c_str());
  }
}

// At start: the saved numbers, shown in the text field in the tool's format.
inline void LoadPrismCustom() {
  std::array<float, 27> values = {};
  for (size_t i = 0; i < kPrismCustomKeys.size(); ++i) {
    std::array<char, 512> numbers = {};
    size_t size = numbers.size() - 1u;  // the last char stays the terminator
    if (!reshade::get_config_value(nullptr, renodx::utils::settings::global_name.c_str(), kPrismCustomKeys[i],
                                   numbers.data(), &size)) {
      prism_custom_status = "Paste the text of Copy HLSL here.";
      return;
    }
    if (ParsePrismNumbers(numbers.data(), numbers.data() + std::strlen(numbers.data()), &values[i * 9]) == nullptr) {
      prism_custom_status = "Saved custom primaries unreadable, paste them again.";
      return;
    }
  }
  std::string text;
  for (size_t i = 0; i < kPrismCustomNames.size(); ++i) {
    text += "static const float3x3 " + std::string(kPrismCustomNames[i]) + " = {\n";
    for (int j = 0; j < 9; ++j) {
      text += (j % 3 == 0 ? "  " : ", ");
      AppendPrismNumber(&text, values[i * 9 + j]);
      text += 'f';
      if (j % 3 == 2) text += (j < 8 ? ",\n" : "\n");
    }
    text += "};\n\n";
  }
  text.copy(prism_custom_text.data(), prism_custom_text.size() - 1u);
  SetPrismCustom(values);
}

// Bloom: each type keeps its own values (like the AO modes), so the types can be compared as each
// is set up. Vanilla keeps the keys from when the sliders were shared (users' values stay with it),
// Pyramid's keys end in "Pyramid", Glare's in "Glare". ApplyDerivedSettings copies the active type's
// values into the shader data.
inline constexpr float kBloomVanilla = 0.f;
inline constexpr float kBloomPyramid = 1.f;
inline constexpr float kBloomGlare = 2.f;

struct BloomModeValues {
  float bloom = 1.f;
  float saturation = 1.f;
  float threshold = 0.f;
  float knee = 0.f;
  float radius = 1.f;
  float glare = 0.5f;
  float glare_length = 1.f;
};
inline BloomModeValues bloom_vanilla_values;
inline BloomModeValues bloom_pyramid_values;
inline BloomModeValues bloom_glare_values;

inline BloomModeValues& BloomValues(float mode) {
  if (mode == kBloomPyramid) return bloom_pyramid_values;
  if (mode == kBloomGlare) return bloom_glare_values;
  return bloom_vanilla_values;
}

inline void ApplyDerivedSettings() {
  const auto& bloom = BloomValues(shader_injection.custom_bloom_mode);
  shader_injection.custom_bloom = bloom.bloom;
  shader_injection.custom_bloom_saturation = bloom.saturation;
  shader_injection.custom_bloom_threshold = bloom.threshold;
  shader_injection.custom_bloom_knee = bloom.knee;
  shader_injection.custom_bloom_radius = bloom.radius;
  shader_injection.custom_bloom_glare = bloom.glare;
  shader_injection.custom_bloom_glare_length = bloom.glare_length;

  const auto& values = AoValues(shader_injection.custom_ao_mode);
  shader_injection.custom_ao_quality = values.quality;
  shader_injection.custom_ao_strength = values.strength;
  shader_injection.custom_ao_radius = values.radius;
  shader_injection.custom_ao_resolution = shader_injection.custom_ao_mode == ao_full::kModeCortao ? 1.f : values.resolution;
  shader_injection.custom_sky_occlusion = values.sky_occlusion_on != 0.f ? values.sky_occlusion : 0.f;
  shader_injection.custom_sky_occlusion_range = values.sky_occlusion_range;
  shader_injection.custom_sky_occlusion_quality = values.sky_occlusion_quality;
  shader_injection.custom_brdf_diffuse = brdf_lights_off != 0.f ? 4.f : std::min(brdf_diffuse, 3.f);
  shader_injection.custom_sss_point_lights = sss_point_lights == 0.f ? 0.f : (sss_point_lights_mask != 0.f ? 2.f : 1.f);
  if (ao_resolution_setting != nullptr) {
    ao_resolution_setting->tooltip = (shader_injection.custom_ao_mode == ao_full::kModeCortao
                                          ? AO_RESOLUTION_CORTAO_TOOLTIP
                                          : AO_RESOLUTION_TOOLTIP);
  }
}

inline renodx::utils::settings::Setting* AoModeSetting(float mode, renodx::utils::settings::Setting setting) {
  if (mode == ao_full::kModeGtvbao) {
    setting.key += "GTVBAO";
  } else if (mode == ao_full::kModeVanilla) {
    setting.key += "Vanilla";
  }
  setting.is_visible = [mode, visible = setting.is_visible]() {
    return shader_injection.custom_ao_mode == mode && visible();
  };
  setting.on_change_value = [](float, float) { ApplyDerivedSettings(); };
  return new renodx::utils::settings::Setting(std::move(setting));
}

inline renodx::utils::settings::Setting* BloomModeSetting(float mode, renodx::utils::settings::Setting setting) {
  if (mode == kBloomPyramid) {
    setting.key += "Pyramid";
  } else if (mode == kBloomGlare && setting.key != "FxBloomGlareStrength" && setting.key != "FxBloomGlareLength") {
    setting.key += "Glare";
  }
  setting.is_visible = [mode, visible = setting.is_visible]() {
    return shader_injection.custom_bloom_mode == mode && visible();
  };
  setting.on_change_value = [](float, float) { ApplyDerivedSettings(); };
  return new renodx::utils::settings::Setting(std::move(setting));
}

inline renodx::utils::settings::Setting* BloomStrengthSetting(float mode) {
  return BloomModeSetting(mode, {
      .key = "FxBloom",
      .binding = &BloomValues(mode).bloom,
      .default_value = 100.f,
      .label = "Bloom",
      .section = "Bloom",
      .tooltip = "Linear scale of the bloom. 100 = vanilla, 0 = off.",
      .max = 200.f,
      .parse = [](float value) { return value * 0.01f; },
  });
}

inline renodx::utils::settings::Setting* BloomSaturationSetting(float mode) {
  return BloomModeSetting(mode, {
      .key = "FxBloomSaturation",
      .binding = &BloomValues(mode).saturation,
      .default_value = 50.f,
      .label = "Bloom Saturation",
      .section = "Bloom",
      .tooltip = "Brightness driven color push of the bloom. 50 = vanilla, lower is greyer, higher more colorful.",
      .max = 100.f,
      .parse = [](float value) { return value * 0.02f; },
      .is_visible = &IsAdvancedMode,
  });
}

inline renodx::utils::settings::Setting* BloomThresholdSetting(float mode) {
  return BloomModeSetting(mode, {
      .key = "FxBloomThreshold",
      .binding = &BloomValues(mode).threshold,
      .default_value = 0.f,
      .label = "Bloom Threshold Lift",
      .section = "Bloom",
      .tooltip = "Added to the game's bloom threshold. 0 = vanilla, higher stops mid-bright surfaces from glowing.",
      .max = 1.f,
      .format = "%.2f",
      .is_visible = &IsAdvancedMode,
  });
}

inline renodx::utils::settings::Setting* BloomKneeSetting(float mode) {
  return BloomModeSetting(mode, {
      .key = "FxBloomKnee",
      .binding = &BloomValues(mode).knee,
      .default_value = 0.f,
      .label = "Bloom Knee",
      .section = "Bloom",
      .tooltip = "Soft transition around the threshold. A lifted threshold already gets half its lift as knee.",
      .max = 1.f,
      .format = "%.2f",
      .is_visible = &IsAdvancedMode,
  });
}

inline renodx::utils::settings::Setting* BloomRadiusSetting(float mode) {
  return BloomModeSetting(mode, {
      .key = "FxBloomRadius",
      .binding = &BloomValues(mode).radius,
      .default_value = 100.f,
      .label = "Bloom Radius",
      .section = "Bloom",
      .tooltip = mode == kBloomVanilla ? "Radius of the game's bloom. Above 100 the glow spreads further than the game's."
                 : mode == kBloomPyramid
                     ? "How much of the glow goes to the wide levels. Above 100 it spreads further than the game's."
                     : "From a tight core towards the long veil. Above 100 it spreads further than the game's.",
      .max = 200.f,
      .parse = [](float value) { return value * 0.01f; },
      .is_visible = &IsAdvancedMode,
  });
}

inline bool IsAoModeAdvanced(float mode) { return shader_injection.custom_ao_mode == mode && IsAdvancedMode(); }

inline renodx::utils::settings::Setting* AoQualitySetting(float mode) {
  const bool gtvbao = mode == ao_full::kModeGtvbao;
  return AoModeSetting(mode, {
      .key = "AOQuality",
      .binding = &AoValues(mode).quality,
      .value_type = renodx::utils::settings::SettingValueType::INTEGER,
      .default_value = gtvbao ? 1.f : 3.f,
      .label = "Quality",
      .section = "Ambient Occlusion",
      .tooltip = gtvbao ? "Directions x steps per pixel. Low 4x4, Medium 6x6, High 8x8, Ultra 9x12 (vanilla 6x3).\n"
                          "Ultra costs a lot more than Medium."
                        : "Occluder samples per pixel (16 rays). Low 8, Medium 12, High 16, Ultra 24.",
      .labels = {"Low", "Medium", "High", "Ultra"},
  });
}

inline renodx::utils::settings::Setting* AoStrengthSetting(float mode) {
  return AoModeSetting(mode, {
      .key = "AOStrength",
      .binding = &AoValues(mode).strength,
      .default_value = 100.f,
      .label = "Strength",
      .section = "Ambient Occlusion",
      .max = 200.f,
      .parse = [](float value) { return value * 0.01f; },
  });
}

inline renodx::utils::settings::Setting* AoRadiusSetting(float mode) {
  return AoModeSetting(mode, {
      .key = "AORadius",
      .binding = &AoValues(mode).radius,
      .default_value = 80.f,
      .label = "Radius",
      .section = "Ambient Occlusion",
      .tooltip = "Scales the game's AO radius.",
      .min = 25.f,
      .max = 300.f,
      .parse = [](float value) { return value * 0.01f; },
      .is_visible = &IsAdvancedMode,
  });
}

inline bool SkyOcclusionAvailable() {
  return shader_injection.custom_ao_mode == ao_full::kModeCortao || shader_injection.custom_ao_resolution != 0.f;
}

inline renodx::utils::settings::Setting* SkyOcclusionToggleSetting(float mode) {
  return AoModeSetting(mode, {
      .key = "AOSkyOcclusionOn",
      .binding = &AoValues(mode).sky_occlusion_on,
      .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
      .default_value = 0.f,
      .label = "Sky Occlusion",
      .section = "Ambient Occlusion",
      .tooltip = "Large scale AO: darkens the ambient light under roofs, trees and overhangs, between buildings and\n"
                 "below cliffs, also where screen space AO can't see the cover. Built from a top down height map of\n"
                 "everything that casts sun shadows.\n"
                 "Only works where the game draws sun shadows: no effect in caves and some areas without open sky\n"
                 "(e.g. dense forests).\n"
                 "Needs full resolution AO: CORTAO, or Vanilla / GT-VBAO with Resolution Full (Advanced).",
      .is_enabled = &SkyOcclusionAvailable,
  });
}

inline renodx::utils::settings::Setting* SkyOcclusionSetting(float mode) {
  return AoModeSetting(mode, {
      .key = "AOSkyOcclusionStrength",
      .binding = &AoValues(mode).sky_occlusion,
      .default_value = 30.f,
      .label = "Sky Occlusion Strength",
      .section = "Ambient Occlusion",
      .tooltip = "How much the sky occlusion darkens the ambient light. 100 = the full physical amount, which looks\n"
                 "too dark in many interiors (the game's ambient there is already authored dark).",
      .max = 100.f,
      .is_enabled = [mode]() { return AoValues(mode).sky_occlusion_on != 0.f && SkyOcclusionAvailable(); },
      .parse = [](float value) { return value * 0.01f; },
  });
}

inline renodx::utils::settings::Setting* SkyOcclusionRangeSetting(float mode) {
  return AoModeSetting(mode, {
      .key = "AOSkyOcclusionRange",
      .binding = &AoValues(mode).sky_occlusion_range,
      .default_value = 256.f,
      .label = "Sky Occlusion Range",
      .section = "Ambient Occlusion",
      .tooltip = "How far around each pixel the sky occlusion looks for cover, in meters.\n"
                 "Large values let mountains and big buildings give cover far away. Limited by the game's\n"
                 "shadow distance: beyond it the game draws no shadow casters (the log lists the cascades' extent).",
      .min = 8.f,
      .max = 1024.f,
      .format = "%.0f m",
      .is_enabled = &sky_occlusion::Enabled,
      .is_visible = &IsAdvancedMode,
  });
}

inline renodx::utils::settings::Setting* SkyOcclusionQualitySetting(float mode) {
  return AoModeSetting(mode, {
      .key = "AOSkyOcclusionQuality",
      .binding = &AoValues(mode).sky_occlusion_quality,
      .value_type = renodx::utils::settings::SettingValueType::INTEGER,
      .default_value = 1.f,
      .label = "Sky Occlusion Quality",
      .section = "Ambient Occlusion",
      .tooltip = mode != ao_full::kModeCortao
                     ? "Directions searched per frame: Performance 4, Quality 8.\n"
                       "The search rotates every frame and the AO's temporal pass averages it; Performance can\n"
                       "show a little more noise right after fast camera moves."
                     : "Steps per direction: Performance 4, Quality 6.\n"
                       "The search rotates every frame and the AO's temporal pass averages it; Performance can\n"
                       "show a little more noise right after fast camera moves.",
      .labels = {"Performance", "Quality"},
      .is_enabled = &sky_occlusion::Enabled,
      .is_visible = &IsAdvancedMode,
  });
}

inline renodx::utils::settings::Settings settings = {
    new renodx::utils::settings::Setting{
        .key = "SettingsMode",
        .binding = &settings_mode,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 0.f,
        .can_reset = false,
        .label = "Settings Mode",
        .tooltip = "Simple: the main settings. Advanced: all sliders for fine tuning.\n"
                   "Hidden sliders keep their values.",
        .labels = {"Simple", "Advanced"},
        .is_global = true,
    },
    tone_map_setting = new renodx::utils::settings::Setting{
        .key = "ToneMapType",
        .binding = &shader_injection.tone_map_type,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 2.f,
        .can_reset = true,
        .label = "Tone Mapper",
        .section = "Tone Mapping",
        .tooltip = "Vanilla: the game's own look (clipped).\n"
                   "None: no tone mapping, highlights clip at peak brightness.\n"
                   "PsychoV: ShortFuse's perceptual tone mapper.\n"
                   "RenoDRT: RenoDX's display rendering transform, with its own fine tuning options.\n"
                   "Prism (Advanced, experimental): Jon's tone mapper, per channel in BT.2020. For now it needs\n"
                   "Hue Shift at 100 (default) so bright neon pales like in SDR; primaries tuned for FFXIV will\n"
                   "make that unnecessary.",
        .labels = {"Vanilla", "None", "PsychoV", "RenoDRT", "Prism"},
    },
    new renodx::utils::settings::Setting{
        .key = "PrismPrimaries",
        .binding = &shader_injection.custom_prism_primaries,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 0.f,
        .label = "Prism Primaries",
        .section = "Tone Mapping",
        .tooltip = "Test of Prism's working primaries (the basis its shoulder runs in, per channel).\n"
                   "BT.2020: neutral, needs Hue Shift at 100 so bright neon pales like in SDR.\n"
                   "High Integration: Prism's primaries for very wide colors (suggested by Jon for FFXIV).\n"
                   "Prism Default: Prism's primaries for games that tone map in BT.709.\n"
                   "Custom: your own, made in Jon's Prism Primary Tool (Copy HLSL, then paste below).",
        .labels = {"BT.2020", "High Integration", "Prism Default", "Custom"},
        .is_visible = []() { return shader_injection.tone_map_type == TONE_MAP_TYPE_PRISM; },
    },
    new renodx::utils::settings::Setting{
        .value_type = renodx::utils::settings::SettingValueType::CUSTOM,
        .section = "Tone Mapping",
        .on_draw = []() {
          if (ImGui::Button("Open Prism Primary Tool")) {
            renodx::utils::platform::LaunchURL(kPrismToolUrl);
          }
          if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", kPrismToolUrl);
          ImGui::SameLine();
          ImGui::TextDisabled("Set it up there, press Copy HLSL and paste the text below.");
          if (ImGui::InputTextMultiline("##PrismCustomHlsl", prism_custom_text.data(), prism_custom_text.size(),
                                        ImVec2(-FLT_MIN, ImGui::GetTextLineHeightWithSpacing() * 10.f))) {
            ReadPrismCustomText();
          }
          ImGui::TextColored(prism_custom_ok ? ImVec4(0.5f, 0.9f, 0.5f, 1.f) : ImVec4(1.f, 0.6f, 0.4f, 1.f), "%s",
                             prism_custom_status.c_str());
          if (!prism_custom_ok && shader_injection.custom_prism_custom_valid == 0.f) {
            ImGui::TextDisabled("Until then Prism runs with the BT.2020 primaries.");
          }
          return false;
        },
        .is_visible = []() {
          return shader_injection.tone_map_type == TONE_MAP_TYPE_PRISM
                 && shader_injection.custom_prism_primaries == kPrismPrimariesCustom;
        },
    },
    new renodx::utils::settings::Setting{
        .value_type = renodx::utils::settings::SettingValueType::TEXT,
        .label = "SDR display (Windows HDR off): brightness fixed at 80 nits (and SDR gamma with scRGB output).",
        .section = "Tone Mapping",
        .tint = 0x5F9FFF,
        .is_visible = []() { return !IsHdrDisplay(); },
    },
    peak_nits_setting = new renodx::utils::settings::Setting{
        .key = "ToneMapPeakNits",
        .binding = &shader_injection.peak_white_nits,
        .default_value = 1000.f,
        .can_reset = true,
        .label = "Peak Brightness",
        .section = "Tone Mapping",
        .tooltip = "Sets the value of peak white in nits",
        .min = 48.f,
        .max = 4000.f,
        .is_enabled = &IsHdrDisplay,
    },
    game_nits_setting = new renodx::utils::settings::Setting{
        .key = "ToneMapGameNits",
        .binding = &shader_injection.diffuse_white_nits,
        .default_value = 203.f,
        .label = "Game Brightness",
        .section = "Tone Mapping",
        .tooltip = "Sets the value of 100% white in nits",
        .min = 48.f,
        .max = 500.f,
        .is_enabled = &IsHdrDisplay,
    },
    ui_nits_setting = new renodx::utils::settings::Setting{
        .key = "ToneMapUINits",
        .binding = &shader_injection.graphics_white_nits,
        .default_value = 203.f,
        .label = "UI Brightness",
        .section = "Tone Mapping",
        .tooltip = "Sets the brightness of UI and HUD elements in nits",
        .min = 48.f,
        .max = 500.f,
        .is_enabled = &IsHdrDisplay,
    },
    new renodx::utils::settings::Setting{
        .key = "WhitePoint",
        .binding = &shader_injection.swap_chain_custom_color_space,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 0.f,
        .label = "White Point",
        .section = "Tone Mapping",
        .tooltip = "Applied at the output, affects game and UI.",
        .labels = {"US Modern (D65)", "JPN Modern (D93)"},
        .is_visible = &IsAdvancedMode,
    },
    new renodx::utils::settings::Setting{
        .key = "ToneMapMethod",
        .binding = &shader_injection.reno_drt_tone_map_method,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 0.f,
        .label = "RenoDRT Curve",
        .section = "Tone Mapping",
        .tooltip = "Highlight roll off of RenoDRT.\n"
                   "Reinhard: classic, gradual roll off. Neutwo: stays closer to the untouched image until the highlights.",
        .labels = {"Reinhard", "Neutwo"},
        .parse = [](float value) { return value == 0.f ? 1.f : 3.f; },  // renodrt tone_map_method
        .is_visible = []() { return IsRenoDrt() && IsAdvancedMode(); },
    },
    new renodx::utils::settings::Setting{
        .key = "ToneMapScaling",
        .binding = &shader_injection.reno_drt_scaling_method,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 0.f,
        .label = "Scaling",
        .section = "Tone Mapping",
        .tooltip = "Luminance: scales colors consistently.\n"
                   "Per Channel: tone maps each color channel, saturates and blows out sooner.\n"
                   "Max Channel: scales by the brightest channel, keeps saturated colors darker.",
        .labels = {"Luminance", "Per Channel", "Max Channel"},
        .is_visible = []() { return IsRenoDrt() && IsAdvancedMode(); },
    },
    new renodx::utils::settings::Setting{
        .key = "ToneMapWorkingColorSpace",
        .binding = &shader_injection.tone_map_working_color_space,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 0.f,
        .label = "Working Color Space",
        .section = "Tone Mapping",
        .tooltip = "Color space RenoDRT tone maps in.",
        .labels = {"BT709", "BT2020", "AP1"},
        .is_visible = []() { return IsRenoDrt() && IsAdvancedMode(); },
    },
    new renodx::utils::settings::Setting{
        .key = "ToneMapHueProcessor",
        .binding = &shader_injection.tone_map_hue_processor,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 0.f,
        .label = "Hue Processor",
        .section = "Tone Mapping",
        .tooltip = "Color model for RenoDRT's hue correction, saturation and blowout.",
        .labels = {"OKLab", "ICtCp", "darkTable UCS"},
        .is_visible = []() { return IsRenoDrt() && IsAdvancedMode(); },
    },
    new renodx::utils::settings::Setting{
        .key = "ToneMapHueCorrection",
        .binding = &shader_injection.tone_map_hue_correction,
        .default_value = 100.f,
        .label = "Hue Correction",
        .section = "Tone Mapping",
        .tooltip = "How much RenoDRT keeps the hue of its input (Hue Shift runs after it).\n"
                   "Lower lets the tone curve shift bright colors (mostly with Per Channel scaling).",
        .max = 100.f,
        .parse = [](float value) { return value * 0.01f; },
        .is_visible = []() { return IsRenoDrt() && IsAdvancedMode(); },
    },
    new renodx::utils::settings::Setting{
        .key = "ToneMapWhiteClip",
        .binding = &shader_injection.reno_drt_white_clip,
        .default_value = 100.f,
        .label = "White Clip",
        .section = "Tone Mapping",
        .tooltip = "Scene brightness (relative to game white) that reaches peak brightness.\n"
                   "Lower: highlights reach the peak sooner and look brighter. RenoDRT and Prism never go\n"
                   "below Peak Brightness / Game Brightness (1050 / 203 = 5.2), lower values act like that.",
        .min = 1.f,
        .max = 100.f,
        .is_visible = []() { return IsRenoDrtOrPrism() && IsAdvancedMode(); },
    },
    new renodx::utils::settings::Setting{
        .key = "ToneMapClampColorSpace",
        .binding = &shader_injection.tone_map_clamp_color_space,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 0.f,
        .label = "Clamp Color Space",
        .section = "Tone Mapping",
        .tooltip = "Removes colors outside this color space after RenoDRT.",
        .labels = {"None", "BT709", "BT2020", "AP1"},
        .parse = [](float value) { return value - 1.f; },
        .is_visible = []() { return IsRenoDrt() && IsAdvancedMode(); },
    },
    new renodx::utils::settings::Setting{
        .key = "ToneMapClampPeak",
        .binding = &shader_injection.tone_map_clamp_peak,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 1.f,
        .label = "Clamp Peak",
        .section = "Tone Mapping",
        .tooltip = "Limits each channel to peak brightness in this color space after RenoDRT.",
        .labels = {"None", "BT709", "BT2020", "AP1"},
        .parse = [](float value) { return value - 1.f; },
        .is_visible = []() { return IsRenoDrt() && IsAdvancedMode(); },
    },
    new renodx::utils::settings::Setting{
        .key = "ColorGradeEyeAdaptation",
        .binding = &shader_injection.custom_eye_adaptation,
        .default_value = 100.f,
        .label = "Eye Adaptation",
        .section = "Color Grading",
        .tooltip = "How much the game brightens the image when the view gets darker (e.g. looking at the\n"
                   "night sky, which lifts the blacks to gray). 100 = vanilla, 0 = never brighter than the\n"
                   "area's base exposure (interiors keep their own, brighter base).\n"
                   "Bloom, effects and Reactive Pupils follow it.",
        .max = 100.f,
        .parse = [](float value) { return value * 0.01f; },
    },
    new renodx::utils::settings::Setting{
        .key = "ColorGradeExposure",
        .binding = &shader_injection.tone_map_exposure,
        .default_value = 1.f,
        .label = "Exposure",
        .section = "Color Grading",
        .max = 2.f,
        .format = "%.2f",
        .is_enabled = []() { return shader_injection.tone_map_type >= 1; },
    },
    new renodx::utils::settings::Setting{
        .key = "ColorGradeHighlights",
        .binding = &shader_injection.tone_map_highlights,
        .default_value = 50.f,
        .label = "Highlights",
        .section = "Color Grading",
        .max = 100.f,
        .is_enabled = &IsToneMapperActive,
        .parse = [](float value) { return value * 0.02f; },
    },
    new renodx::utils::settings::Setting{
        .key = "ColorGradeShadows",
        .binding = &shader_injection.tone_map_shadows,
        .default_value = 50.f,
        .label = "Shadows",
        .section = "Color Grading",
        .max = 100.f,
        .is_enabled = &IsToneMapperActive,
        .parse = [](float value) { return value * 0.02f; },
    },
    new renodx::utils::settings::Setting{
        .key = "ColorGradeContrast",
        .binding = &shader_injection.tone_map_contrast,
        .default_value = 50.f,
        .label = "Contrast",
        .section = "Color Grading",
        .tooltip = "50 = neutral. PsychoV: cone response (50 = vanilla contrast).",
        .max = 100.f,
        .is_enabled = &IsToneMapperActive,
        .parse = [](float value) { return value * 0.02f; },
    },
    new renodx::utils::settings::Setting{
        .key = "ColorGradeSaturation",
        .binding = &shader_injection.tone_map_saturation,
        .default_value = 50.f,
        .label = "Saturation",
        .section = "Color Grading",
        .max = 100.f,
        .is_enabled = &IsToneMapperActive,
        .parse = [](float value) { return value * 0.02f; },
    },
    new renodx::utils::settings::Setting{
        .key = "ColorGradeHighlightSaturation",
        .binding = &shader_injection.tone_map_highlight_saturation,
        .default_value = 50.f,
        .label = "Highlight Saturation",
        .section = "Color Grading",
        .tooltip = "RenoDRT and Prism: adds or removes color in highlights. 50 = neutral.",
        .max = 100.f,
        .parse = [](float value) { return value * 0.02f; },
        .is_visible = &IsRenoDrtOrPrism,
    },
    new renodx::utils::settings::Setting{
        .key = "ColorGradeBlowout",
        .binding = &shader_injection.tone_map_blowout,
        .default_value = 0.f,
        .label = "Blowout",
        .section = "Color Grading",
        .tooltip = "RenoDRT and Prism: desaturates very bright highlights towards white, like overexposure.",
        .max = 100.f,
        .parse = [](float value) { return value * 0.01f; },
        .is_visible = &IsRenoDrtOrPrism,
    },
    new renodx::utils::settings::Setting{
        .key = "ColorGradeFlare",
        .binding = &shader_injection.tone_map_flare,
        .default_value = 0.f,
        .label = "Flare",
        .section = "Color Grading",
        .tooltip = "RenoDRT and Prism: flare/glare compensation, deepens the darkest shadows.",
        .max = 100.f,
        .parse = [](float value) { return value * 0.02f; },
        .is_visible = &IsRenoDrtOrPrism,
    },
    new renodx::utils::settings::Setting{
        .key = "ColorGradeLUTStrength",
        .binding = &shader_injection.custom_lut_strength,
        .default_value = 100.f,
        .label = "LUT Strength",
        .section = "Color Grading",
        .tooltip = "Strength of the game's color grading LUT and filters.",
        .max = 100.f,
        .is_enabled = []() { return shader_injection.tone_map_type >= 1; },
        .parse = [](float value) { return value * 0.01f; },
        .is_visible = &IsAdvancedMode,
    },
    new renodx::utils::settings::Setting{
        .key = "ColorGradeBlackFloorOffset",
        .binding = &shader_injection.custom_black_floor_offset,
        .default_value = -0.02f,
        .label = "Black Floor Offset",
        .section = "Color Grading",
        .tooltip = "Offset for the black lift of the game's color filter. It never goes negative.\n"
                   "The game often uses about 0.02 to brighten darker scenes slightly, -0.02 removes that.",
        .min = -0.1f,
        .max = 0.f,
        .format = "%.3f",
        .is_enabled = []() { return shader_injection.tone_map_type >= 1; },
        .is_visible = &IsAdvancedMode,
    },
    new renodx::utils::settings::Setting{
        .key = "ColorGradeHueShift",
        .binding = &shader_injection.custom_hue_shift,
        .default_value = 100.f,
        .label = "Hue Shift",
        .section = "Color Grading",
        .tooltip = "Color of lights the game clips. Its clip shifts their hue and pales them\n"
                   "(purple neon turns pale pink). 100 = hue and saturation like SDR where the game clips,\n"
                   "0 = the light's own color. Brightness stays HDR; unclipped colors are untouched.\n"
                   "Off with the tone mapper None, which shows the game's signal untouched.",
        .max = 100.f,
        .is_enabled = []() { return shader_injection.tone_map_type >= 2; },
        .parse = [](float value) { return value * 0.01f; },
        .is_visible = &IsAdvancedMode,
    },
    new renodx::utils::settings::Setting{
        .key = "ColorGradeHueShiftMode",
        .binding = &shader_injection.custom_hue_shift_mode,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 0.f,
        .label = "Hue Shift Mode",
        .section = "Color Grading",
        .tooltip = "After Tone Map: hue, saturation and brightness of clipped lights follow the SDR clip.\n"
                   "Before Tone Map (test): only the hue turns, before the tone mapper, which then pales\n"
                   "bright lights its own way (each tone mapper keeps more of its look).",
        .labels = {"After Tone Map", "Before Tone Map (hue only)"},
        .is_enabled = []() { return shader_injection.tone_map_type >= 2 && shader_injection.custom_hue_shift > 0.f; },
        .is_visible = &IsAdvancedMode,
    },
    new renodx::utils::settings::Setting{
        .key = "ColorGradeHueShiftWhite",
        .binding = &shader_injection.custom_hue_shift_white,
        .default_value = 80.f,
        .label = "Hue Shift White",
        .section = "Color Grading",
        .tooltip = "How white Hue Shift pales very bright lights. Vanilla clips a light far over its range\n"
                   "to plain white; here the clip is taken with the light at most this many times over it.\n"
                   "Lower keeps more of the light's color (purple neon: pink core), higher is whiter like SDR.",
        .min = 1.f,
        .max = 100.f,
        .is_enabled = []() { return shader_injection.tone_map_type >= 2 && shader_injection.custom_hue_shift > 0.f; },
        .is_visible = &IsAdvancedMode,
    },
    new renodx::utils::settings::Setting{
        .key = "ColorGradeHueShiftBrightness",
        .binding = &shader_injection.custom_hue_shift_brightness,
        .default_value = 100.f,
        .label = "Hue Shift Brightness",
        .section = "Color Grading",
        .tooltip = "How much brighter a light gets for the color Hue Shift takes away. Saturated colors look\n"
                   "brighter than they measure, so a paled light needs some more to look as bright.\n"
                   "0 = same lightness as the tone mapper's color.",
        .max = 200.f,
        .is_enabled = []() {
          return shader_injection.tone_map_type >= 2 && shader_injection.custom_hue_shift > 0.f
                 && shader_injection.custom_hue_shift_mode == 0.f;
        },
        .parse = [](float value) { return value * 0.01f; },
        .is_visible = &IsAdvancedMode,
    },
    new renodx::utils::settings::Setting{
        .key = "FxVignette",
        .binding = &shader_injection.custom_vignette,
        .default_value = 100.f,
        .label = "Vignette",
        .section = "Effects",
        .tooltip = "Vignette strength, if enabled in the game options.",
        .max = 100.f,
        .parse = [](float value) { return value * 0.01f; },
    },
    new renodx::utils::settings::Setting{
        .key = "FxSharpening",
        .binding = &shader_injection.custom_sharpening,
        .default_value = 0.f,
        .label = "Sharpening",
        .section = "Effects",
        .tooltip = "AMD FidelityFX RCAS (robust contrast adaptive sharpening) after the upscaler (DLSS, FSR), before the\n"
                   "film grain and the UI. Sharpens edges without halos or clipping. 0 = off.\n"
                   "Don't combine it with the upscaler's own sharpening (e.g. OptiScaler).",
        .max = 100.f,
        .parse = [](float value) { return value * 0.01f; },
    },
    new renodx::utils::settings::Setting{
        .key = "FxFilmGrain",
        .binding = &shader_injection.custom_film_grain,
        .default_value = 0.f,
        .label = "Film Grain",
        .section = "Effects",
        .tooltip = "RenoDX perceptual film grain, game image only.",
        .max = 100.f,
        .is_enabled = []() { return shader_injection.tone_map_type >= 1; },
        .parse = [](float value) { return value * 0.02f; },
    },
    new renodx::utils::settings::Setting{
        .key = "RemoveCutsceneLetterbox",
        .binding = &remove_cutscene_letterbox,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 0.f,
        .label = "Remove Cutscene Letterbox",
        .section = "Effects",
        .tooltip = "Removes the black bars at the sides of cutscenes on displays wider than 16:9.\n"
                   "The shots are framed for 16:9: the sides can show unfinished scenery.",
    },
    new renodx::utils::settings::Setting{
        .key = "RenderReShadeBeforeUI",
        .binding = &scene_finish::render_reshade_before_ui,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 0.f,
        .label = "ReShade Before UI",
        .section = "Effects",
        .tooltip = "Renders the ReShade effects onto the game image before the UI is drawn.\n"
                   "Where the game draws no scene (loading screens), they run at the end of the frame as usual.",
    },
    new renodx::utils::settings::Setting{
        .key = "FxBloomMode",
        .binding = &shader_injection.custom_bloom_mode,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 0.f,
        .label = "Bloom Type",
        .section = "Bloom",
        .tooltip = "Vanilla: the game's two blur levels.\n"
                   "Pyramid: six levels, a wider and smoother glow (Jimenez, Call of Duty: AW).\n"
                   "Glare: like a lens or the eye: a tight core and a long faint veil, and very bright\n"
                   "lights throw six rayed stars (Glare, Glare Length).\n"
                   "All use the game's threshold. Each type keeps its own settings below.",
        .labels = {"Vanilla", "Pyramid", "Glare"},
        .on_change_value = [](float, float) { ApplyDerivedSettings(); },
    },
    BloomStrengthSetting(kBloomVanilla),
    BloomStrengthSetting(kBloomPyramid),
    BloomStrengthSetting(kBloomGlare),
    BloomModeSetting(kBloomGlare, {
        .key = "FxBloomGlareStrength",
        .binding = &bloom_glare_values.glare,
        .default_value = 50.f,
        .label = "Glare",
        .section = "Bloom",
        .tooltip = "Strength of the star rays of very bright lights. 0 = only the glow.",
        .max = 100.f,
        .parse = [](float value) { return value * 0.01f; },
    }),
    BloomModeSetting(kBloomGlare, {
        .key = "FxBloomGlareLength",
        .binding = &bloom_glare_values.glare_length,
        .default_value = 100.f,
        .label = "Glare Length",
        .section = "Bloom",
        .tooltip = "Length of the star rays. 100 = default.",
        .max = 200.f,
        .parse = [](float value) { return value * 0.01f; },
    }),
    BloomSaturationSetting(kBloomVanilla),
    BloomSaturationSetting(kBloomPyramid),
    BloomSaturationSetting(kBloomGlare),
    BloomThresholdSetting(kBloomVanilla),
    BloomThresholdSetting(kBloomPyramid),
    BloomThresholdSetting(kBloomGlare),
    BloomKneeSetting(kBloomVanilla),
    BloomKneeSetting(kBloomPyramid),
    BloomKneeSetting(kBloomGlare),
    BloomRadiusSetting(kBloomVanilla),
    BloomRadiusSetting(kBloomPyramid),
    BloomRadiusSetting(kBloomGlare),
    new renodx::utils::settings::Setting{
        .key = "FogStrength",
        .binding = &shader_injection.custom_fog_strength,
        .default_value = 100.f,
        .label = "Fog Strength",
        .section = "Fog",
        .tooltip = "Opacity of the game's distance and height fog (100 = vanilla).\n"
                   "Water, glass and effects fog themselves and keep the vanilla fog.",
        .max = 100.f,
        .parse = [](float value) { return value * 0.01f; },
    },
    new renodx::utils::settings::Setting{
        .key = "FogHuePreservation",
        .binding = &shader_injection.custom_fog_hue,
        .default_value = 0.f,
        .label = "Fog Hue Preservation",
        .section = "Fog",
        .tooltip = "Fogged surfaces keep their own hue and part of their saturation instead of taking the fog's tint;\n"
                   "the brightness stays the vanilla fog's. 0 = vanilla. The sky keeps the vanilla fog.\n"
                   "Water, glass and effects fog themselves and keep the vanilla fog.",
        .max = 100.f,
        .parse = [](float value) { return value * 0.01f; },
    },
    new renodx::utils::settings::Setting{
        .key = "MotionBlur",
        .binding = &shader_injection.custom_motion_blur,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 0.f,
        .label = "Motion Blur",
        .section = "Motion Blur",
        .tooltip = "Per pixel motion blur (camera and objects) from the game's motion vectors.\n"
                   "Applied before the UI, needs the game's ambient occlusion enabled in the graphics settings.",
    },
    new renodx::utils::settings::Setting{
        .key = "MotionBlurCamera",
        .binding = &shader_injection.custom_motion_blur_camera,
        .default_value = 100.f,
        .label = "Camera Motion Blur",
        .section = "Motion Blur",
        .tooltip = "Blur from turning and moving the camera (screen motion blur). 0 = only moving objects blur.",
        .max = 100.f,
        .is_enabled = []() { return shader_injection.custom_motion_blur != 0.f; },
        .parse = [](float value) { return value * 0.01f; },
    },
    new renodx::utils::settings::Setting{
        .key = "MotionBlurObject",
        .binding = &shader_injection.custom_motion_blur_object,
        .default_value = 100.f,
        .label = "Object Motion Blur",
        .section = "Motion Blur",
        .tooltip = "Blur from the objects' own motion (characters, mounts, NPCs, animations), on top of the camera's.",
        .max = 100.f,
        .is_enabled = []() { return shader_injection.custom_motion_blur != 0.f; },
        .parse = [](float value) { return value * 0.01f; },
    },
    new renodx::utils::settings::Setting{
        .key = "MotionBlurShutter",
        .binding = &shader_injection.custom_motion_blur_shutter,
        .default_value = 60.f,
        .label = "Shutter Speed",
        .section = "Motion Blur",
        .tooltip = "Exposure time in seconds (1/x). Lower = longer streaks. Independent of the frame rate.",
        .min = 24.f,
        .max = 1000.f,
        .format = "1/%.0f s",
        .is_enabled = []() { return shader_injection.custom_motion_blur != 0.f; },
        .is_visible = &IsAdvancedMode,
    },
    new renodx::utils::settings::Setting{
        .key = "MotionBlurQuality",
        .binding = &shader_injection.custom_motion_blur_samples,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 1.f,
        .label = "Quality",
        .section = "Motion Blur",
        .tooltip = "Samples per pixel: Low 8, Medium 12, High 16, Ultra 24.",
        .labels = {"Low", "Medium", "High", "Ultra"},
        .is_enabled = []() { return shader_injection.custom_motion_blur != 0.f; },
        .parse = [](float value) { return value < 0.5f ? 8.f : (value < 1.5f ? 12.f : (value < 2.5f ? 16.f : 24.f)); },
        .is_visible = &IsAdvancedMode,
    },
    new renodx::utils::settings::Setting{
        .key = "AOMode",
        .binding = &shader_injection.custom_ao_mode,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 2.f,
        .label = "Ambient Occlusion",
        .section = "Ambient Occlusion",
        .tooltip = "Vanilla: the game's XeGTAO (horizon based); Resolution Full runs it at full resolution (Advanced).\n"
                   "GT-VBAO: visibility bitmask, objects have a thickness, so light passes behind thin ones (no dark halos).\n"
                   "CORTAO: screen space ray traced against circular occluders (Daniel Isheden), always full resolution.\n"
                   "Needs the game's ambient occlusion enabled.",
        .labels = {"Vanilla", "GT-VBAO", "CORTAO"},
        .on_change_value = [](float, float) { ApplyDerivedSettings(); },
    },
    new renodx::utils::settings::Setting{
        .key = "AOResolutionVanilla",
        .binding = &ao_vanilla_values.resolution,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 0.f,
        .label = "Resolution",
        .section = "Ambient Occlusion",
        .tooltip = AO_RESOLUTION_VANILLA_TOOLTIP,
        .labels = {"Half", "Full"},
        .on_change_value = [](float, float) { ApplyDerivedSettings(); },
        .is_visible = []() { return IsAoModeAdvanced(ao_full::kModeVanilla); },
    },
    // GT-VBAO's, also shown (greyed out) with CORTAO.
    ao_resolution_setting = new renodx::utils::settings::Setting{
        .key = "AOResolution",
        .binding = &ao_gtvbao_values.resolution,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 1.f,
        .label = "Resolution",
        .section = "Ambient Occlusion",
        .tooltip = AO_RESOLUTION_TOOLTIP,
        .labels = {"Half", "Full"},
        .is_enabled = []() { return shader_injection.custom_ao_mode == ao_full::kModeGtvbao; },
        .on_change_value = [](float, float) { ApplyDerivedSettings(); },
        .is_visible = []() { return shader_injection.custom_ao_mode != ao_full::kModeVanilla && IsAdvancedMode(); },
    },
    AoQualitySetting(ao_full::kModeGtvbao),
    AoQualitySetting(ao_full::kModeCortao),
    AoStrengthSetting(ao_full::kModeGtvbao),
    AoStrengthSetting(ao_full::kModeCortao),
    AoRadiusSetting(ao_full::kModeGtvbao),
    AoRadiusSetting(ao_full::kModeCortao),
    new renodx::utils::settings::Setting{
        .key = "AOThickness",
        .binding = &shader_injection.custom_ao_thickness,
        .default_value = 20.f,
        .label = "Thickness",
        .section = "Ambient Occlusion",
        .tooltip = "GT-VBAO: assumed thickness of objects, relative to the radius. Lower: more light behind thin objects.",
        .min = 5.f,
        .max = 200.f,
        .parse = [](float value) { return value * 0.01f; },
        .is_visible = []() { return IsAoModeAdvanced(ao_full::kModeGtvbao); },
    },
    new renodx::utils::settings::Setting{
        .key = "AOBackfaceBoost",
        .binding = &shader_injection.custom_ao_backface_boost,
        .default_value = 0.f,
        .label = "Backface Boost",
        .section = "Ambient Occlusion",
        .tooltip = "CORTAO: enlarges occluders seen from behind (thin objects, characters, under benches).\n"
                   "More contact shadow and less light leaking, flat ground is not affected. Too high: overshadowing on stairs.",
        .max = 100.f,
        .parse = [](float value) { return value * 0.01f; },
        .is_visible = []() { return IsAoModeAdvanced(ao_full::kModeCortao); },
    },
    new renodx::utils::settings::Setting{
        .key = "AOSlopeCompensation",
        .binding = &shader_injection.custom_ao_slope_compensation,
        .default_value = 1.f,
        .label = "Slope Compensation",
        .section = "Ambient Occlusion",
        .tooltip = "CORTAO: how much surfaces seen at a steep angle are enlarged to keep their occlusion.\n"
                   "Lower: fades out sooner on slopes (less popping and blotches). Higher: more view independent,\n"
                   "but foliage and walls below ledges get much too dark. 1 = off.",
        .min = 1.f,
        .max = 8.f,
        .format = "%.1f",
        .is_visible = []() { return IsAoModeAdvanced(ao_full::kModeCortao); },
    },
    SkyOcclusionToggleSetting(ao_full::kModeVanilla),
    SkyOcclusionToggleSetting(ao_full::kModeGtvbao),
    SkyOcclusionToggleSetting(ao_full::kModeCortao),
    SkyOcclusionSetting(ao_full::kModeVanilla),
    SkyOcclusionSetting(ao_full::kModeGtvbao),
    SkyOcclusionSetting(ao_full::kModeCortao),
    SkyOcclusionRangeSetting(ao_full::kModeVanilla),
    SkyOcclusionRangeSetting(ao_full::kModeGtvbao),
    SkyOcclusionRangeSetting(ao_full::kModeCortao),
    SkyOcclusionQualitySetting(ao_full::kModeVanilla),
    SkyOcclusionQualitySetting(ao_full::kModeGtvbao),
    SkyOcclusionQualitySetting(ao_full::kModeCortao),
    new renodx::utils::settings::Setting{
        .key = "AODebug",
        .binding = &shader_injection.custom_ao_debug,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 0.f,
        .label = "Debug View",
        .section = "Ambient Occlusion",
        .tooltip = "Shows the ambient occlusion instead of the image (Half: after the game's denoiser, Full: the mod's final full res result).",
        .is_visible = &IsAdvancedMode,
    },
    new renodx::utils::settings::Setting{
        .value_type = renodx::utils::settings::SettingValueType::BUTTON,
        .label = "Log Shadow Cascades",
        .section = "Ambient Occlusion",
        .tooltip = "Writes the extent of the game's sun shadow cascades to reshade.log (with Sky Occlusion on, at the\n"
                   "next frame with sun shadows). The last cascade shows how far Sky Occlusion Range is useful.",
        .is_enabled = &sky_occlusion::Enabled,
        .on_change = []() { sky_occlusion::state.log_requested = true; },
        .is_visible = &IsAdvancedMode,
    },
    new renodx::utils::settings::Setting{
        .key = "BRDFDiffuse",
        .binding = &brdf_diffuse,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 3.f,
        .label = "Diffuse BRDF",
        .section = "Lighting (Experimental)",
        .tooltip = "Diffuse shading of the sun and the point, spot and area lights.\n"
                   "Lambert: vanilla.\n"
                   "EON: energy preserving Oren-Nayar (Portsmouth, Kutz, Hill 2024). Rough surfaces look flatter, more back scattering, no energy loss.\n"
                   "Proxima: the diffuse model of The Callisto Protocol (Jimenez et al. 2023). Roughness dependent, softer light-shadow transition.\n"
                   "Hammon: GGX + Smith matched diffuse (Hammon 2017), the counterpart to the game's specular, with multi scattering.",
        .labels = {"Lambert (Vanilla)", "EON", "Proxima (Callisto)", "Hammon"},
        .on_change_value = [](float, float) { ApplyDerivedSettings(); },
    },
    new renodx::utils::settings::Setting{
        .key = "BRDFLightsOff",
        .binding = &brdf_lights_off,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 0.f,
        .label = "Lights Off (Debug)",
        .section = "Lighting (Experimental)",
        .tooltip = "Removes the diffuse sun and point, spot and area light, to check that the replaced light shaders run\n"
                   "(what stays lit comes from shaders the mod doesn't replace).",
        .on_change_value = [](float, float) { ApplyDerivedSettings(); },
        .is_visible = &IsAdvancedMode,
    },
    new renodx::utils::settings::Setting{
        .key = "BRDFSmoothTerminator",
        .binding = &shader_injection.custom_brdf_smooth_terminator,
        .default_value = 100.f,
        .label = "Smooth Terminator",
        .section = "Lighting (Experimental)",
        .tooltip = "Proxima: softens the hard edge where light turns into self shadow (low poly faceting).",
        .max = 100.f,
        .parse = [](float value) { return value * 0.01f; },
        .is_visible = []() { return brdf_diffuse == 2.f && IsAdvancedMode(); },
    },
    new renodx::utils::settings::Setting{
        .key = "SSSEnable",
        .binding = &shader_injection.custom_sss,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 1.f,
        .label = "Contact Shadows",
        .section = "Lighting (Experimental)",
        .tooltip = "Screen space contact shadows: short shadows of small details the shadow maps miss\n"
                   "(feet, furniture, stones, folds of clothing).",
    },
    new renodx::utils::settings::Setting{
        .key = "SSSLength",
        .binding = &shader_injection.custom_sss_length,
        .default_value = 0.5f,
        .label = "Contact Shadow Length",
        .section = "Lighting (Experimental)",
        .tooltip = "Length of the contact shadows in world units (yalms).",
        .min = 0.05f,
        .max = 2.f,
        .format = "%.2f",
        .is_enabled = []() { return shader_injection.custom_sss != 0.f; },
        .is_visible = &IsAdvancedMode,
    },
    new renodx::utils::settings::Setting{
        .key = "SSSThickness",
        .binding = &shader_injection.custom_sss_thickness,
        .default_value = 0.2f,
        .label = "Contact Shadow Thickness",
        .section = "Lighting (Experimental)",
        .tooltip = "Assumed thickness of objects. Lower: thin objects (grass, fences) cast less false shadow.",
        .min = 0.02f,
        .max = 1.f,
        .format = "%.2f",
        .is_enabled = []() { return shader_injection.custom_sss != 0.f; },
        .is_visible = &IsAdvancedMode,
    },
    new renodx::utils::settings::Setting{
        .key = "SSSStrength",
        .binding = &shader_injection.custom_sss_strength,
        .default_value = 50.f,
        .label = "Contact Shadow Strength",
        .section = "Lighting (Experimental)",
        .max = 100.f,
        .is_enabled = []() { return shader_injection.custom_sss != 0.f; },
        .parse = [](float value) { return value * 0.01f; },
        .is_visible = &IsAdvancedMode,
    },
    new renodx::utils::settings::Setting{
        .key = "SSSPointLights",
        .binding = &sss_point_lights,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 1.f,
        .label = "Contact Shadows: Point Lights",
        .section = "Lighting (Experimental)",
        .tooltip = "Also trace contact shadows for lamps, torches, spot and area lights (interiors, night).\n"
                   "Costs more where many lights overlap.",
        .is_enabled = []() { return shader_injection.custom_sss != 0.f; },
        .on_change_value = [](float, float) { ApplyDerivedSettings(); },
    },
    new renodx::utils::settings::Setting{
        .key = "SSSPointLightsMask",
        .binding = &sss_point_lights_mask,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 0.f,
        .label = "Point Light Shadow Mask (Debug)",
        .section = "Lighting (Experimental)",
        .tooltip = "Shows the contact shadow mask of the point, spot and area lights instead of their light\n"
                   "(white = lit, dark = shadowed).",
        .is_enabled = []() { return shader_injection.custom_sss != 0.f && sss_point_lights != 0.f; },
        .on_change_value = [](float, float) { ApplyDerivedSettings(); },
        .is_visible = &IsAdvancedMode,
    },
    new renodx::utils::settings::Setting{
        .key = "GIEnable",
        .binding = &shader_injection.custom_gi,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 0.f,
        .label = "Global Illumination",
        .section = "Global Illumination",
        .tooltip = "Screen space bounce light: surfaces light their surroundings in their own color\n"
                   "(sunlit walls brighten the ground in front of them, red cloth tints the floor red).\n"
                   "Uses the previous frame's image.",
    },
    new renodx::utils::settings::Setting{
        .key = "GIStrength",
        .binding = &shader_injection.custom_gi_strength,
        .default_value = 200.f,
        .label = "Strength",
        .section = "Global Illumination",
        .tooltip = "Brightness of the bounce light. 100 = physically scaled (subtle: the game's ambient\n"
                   "light is strong and most surfaces are dark), higher makes the colors visible.",
        .max = 500.f,
        .is_enabled = []() { return shader_injection.custom_gi != 0.f; },
        .parse = [](float value) { return value * 0.01f; },
    },
    new renodx::utils::settings::Setting{
        .key = "GIRadius",
        .binding = &shader_injection.custom_gi_radius,
        .default_value = 4.f,
        .label = "Radius",
        .section = "Global Illumination",
        .tooltip = "How far light bounces, in meters. Larger costs more and gets noisier.",
        .min = 1.f,
        .max = 10.f,
        .format = "%.1f m",
        .is_enabled = []() { return shader_injection.custom_gi != 0.f; },
    },
    new renodx::utils::settings::Setting{
        .key = "GIQuality",
        .binding = &shader_injection.custom_gi_quality,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 1.f,
        .label = "Quality",
        .section = "Global Illumination",
        .tooltip = "Directions and steps per pixel and frame: Low 1 x 6, Medium 1 x 10, High 2 x 12.\n"
                   "The directions change every frame and are averaged over time.",
        .labels = {"Low", "Medium", "High"},
        .is_enabled = []() { return shader_injection.custom_gi != 0.f; },
    },
    new renodx::utils::settings::Setting{
        .key = "GIDebug",
        .binding = &shader_injection.custom_gi_debug,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 0.f,
        .label = "Debug View",
        .section = "Global Illumination",
        .tooltip = "Shows only the bounce light on screen, 4x brightened (black = none). In the image it is\n"
                   "multiplied by the surface color, so it looks weaker there.",
        .is_enabled = []() { return shader_injection.custom_gi != 0.f; },
    },
    new renodx::utils::settings::Setting{
        .key = "SSREnable",
        .binding = &shader_injection.custom_ssr,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 0.f,
        .label = "Screen Space Reflections",
        .section = "Screen Space Reflections",
        .tooltip = "Glossy floors, wet stone and metal reflect what is actually on screen (people, pillars,\n"
                   "neon) instead of the game's baked environment map, which stays where a ray finds nothing.\n"
                   "Replaces the game's Real-time Reflections on the world. Uses the previous frame's image.\n"
                   "Water has its own reflections (Water Reflections below).",
    },
    new renodx::utils::settings::Setting{
        .key = "SSRStrength",
        .binding = &shader_injection.custom_ssr_strength,
        .default_value = 100.f,
        .label = "Strength",
        .section = "Screen Space Reflections",
        .tooltip = "How much of the environment map reflection is replaced where a ray hit something.",
        .max = 100.f,
        .is_enabled = []() { return shader_injection.custom_ssr != 0.f; },
        .parse = [](float value) { return value * 0.01f; },
    },
    new renodx::utils::settings::Setting{
        .key = "SSRQuality",
        .binding = &shader_injection.custom_ssr_quality,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 1.f,
        .label = "Quality",
        .section = "Screen Space Reflections",
        .tooltip = "Search limit per ray (Hi-Z cells): Low 48, Medium 96, High 160. Higher finds far hits behind busy scenes; most rays end early, so it costs little.",
        .labels = {"Low", "Medium", "High"},
        .is_enabled = []() { return shader_injection.custom_ssr != 0.f; },
    },
    new renodx::utils::settings::Setting{
        .key = "SSRMaxRoughness",
        .binding = &shader_injection.custom_ssr_max_roughness,
        .default_value = 65.f,
        .label = "Max Roughness",
        .section = "Screen Space Reflections",
        .tooltip = "Rougher surfaces than this keep the environment map. Lower: only mirror like and wet\n"
                   "surfaces, cheaper. Reflections on rougher surfaces are blurred accordingly.",
        .max = 100.f,
        .is_enabled = []() { return shader_injection.custom_ssr != 0.f; },
        .parse = [](float value) { return value * 0.01f; },
    },
    new renodx::utils::settings::Setting{
        .key = "WaterReflections",
        .binding = &water_reflections,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 1.f,
        .label = "Water Reflections",
        .section = "Screen Space Reflections",
        .tooltip = "Improves the game's own water reflections (needs Real-time Reflections in the game's\n"
                   "settings): finds more and closer hits, so ships, rocks and buildings show in the water\n"
                   "instead of a faint smear. Independent of Screen Space Reflections above. Off = vanilla.",
    },
    new renodx::utils::settings::Setting{
        .key = "WaterReflectionSharpness",
        .binding = &shader_injection.custom_water_reflection_sharpness,
        .default_value = 75.f,
        .label = "Water Sharpness",
        .section = "Screen Space Reflections",
        .tooltip = "How sharp the water reflections are where a ray hit. 0 = vanilla, which shows mostly its\n"
                   "blurred copy. The reflection is traced at half resolution; waves still distort it.",
        .max = 100.f,
        .is_enabled = []() { return water_reflections != 0.f; },
        .parse = [](float value) { return value * 0.01f; },
    },
    new renodx::utils::settings::Setting{
        .key = "ReplaceComposite",
        .binding = &replace_composite,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 0.f,
        .label = "Replace Composite (Debug)",
        .section = "Screen Space Reflections",
        .tooltip = "Runs the mod's copy of the game's world composite shader (the one the reflections are built\n"
                   "into) even with Screen Space Reflections off. The image must look exactly the same on and off.",
        .is_visible = &IsAdvancedMode,
    },
    new renodx::utils::settings::Setting{
        .key = "SSRDebug",
        .binding = &shader_injection.custom_ssr_debug,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 0.f,
        .label = "Debug View",
        .section = "Screen Space Reflections",
        .tooltip = "Reflection: only the screen space reflection on the world (black = no hit), before Fresnel\n"
                   "and the surface's specular color.\n"
                   "Reprojection: whether last frame saw the same surface at each pixel (green yes, red no,\n"
                   "yellow off screen, blue no last frame). Edges of objects turn red while moving; whole areas\n"
                   "turning red would mean the reflections read last frame's image at the wrong place.\n"
                   "Raw Trace: the half res rays before they are resolved (noisy on rough surfaces).\n"
                   "Resolved: the rays combined per pixel, before they are averaged over frames.\n"
                   "History: where last frame's reflection was found (green on the surface, blue at the\n"
                   "reflection's mirror image, red nowhere: starts over).",
        .labels = {"Off", "Reflection", "Reprojection", "Raw Trace", "Resolved", "History"},
        .is_enabled = []() { return shader_injection.custom_ssr != 0.f; },
    },
    new renodx::utils::settings::Setting{
        .key = "ReactivePupils",
        .binding = &pupils::setting_enabled,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 1.f,
        .label = "Reactive Pupils",
        .section = "Characters",
        .tooltip = "Pupils narrow in bright light and widen in the dark, following the game's eye adaptation\n"
                   "(vanilla pupils never change). Works with every race, iris size and pupil shape.",
    },
    new renodx::utils::settings::Setting{
        .key = "PupilStrength",
        .binding = &pupils::setting_strength,
        .default_value = 50.f,
        .label = "Pupil Strength",
        .section = "Characters",
        .tooltip = "How strongly the pupils react to the brightness.",
        .is_enabled = []() { return pupils::setting_enabled != 0.f; },
    },
    new renodx::utils::settings::Setting{
        .value_type = renodx::utils::settings::SettingValueType::CUSTOM,
        .section = "Characters",
        .on_draw = []() {
          ImGui::Text("Eye adaptation: exposure %.4f, pupil scale %.2f", pupils::state.exposure,
                      shader_injection.custom_pupil_scale);
          return false;
        },
        .is_visible = []() { return pupils::Enabled() && IsAdvancedMode(); },
    },
    output_mode_setting = new renodx::utils::settings::Setting{
        .key = "OutputMode",
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 0.f,
        .can_reset = false,
        .label = "Output",
        .section = "Display Output",
        .tooltip = "scRGB: Dalamud plugin windows are shown correctly (UI brightness).\n"
                   "HDR10: swap chain proxy, Dalamud windows look broken.\n"
                   "Needs a game restart.",
        .labels = {"scRGB", "HDR10"},
        .is_global = true,
    },
    new renodx::utils::settings::Setting{
        .value_type = renodx::utils::settings::SettingValueType::TEXT,
        .label = "Restart the game to apply the output change.",
        .section = "Display Output",
        .tint = 0xFF5F5F,
        .is_visible = []() { return output_mode_setting->GetValue() != active_output_mode; },
        .is_sticky = true,
    },
    new renodx::utils::settings::Setting{
        .value_type = renodx::utils::settings::SettingValueType::BUTTON,
        .label = "Save Scene EXR",
        .section = "Display Output",
        .tooltip = "Saves the image the tone mappers get as an OpenEXR file in the game folder (scene linear\n"
                   "BT.709, game white = 1, no UI, before exposure, Hue Shift and LUTs), for tuning tone mappers in\n"
                   "tools like Jon's Prism Primary & Grading Tester. The next frame shows the raw image once.",
        .on_change = []() { scene_capture::Request(); },
        .is_visible = &IsAdvancedMode,
    },
    new renodx::utils::settings::Setting{
        .key = "RememberPreset",
        .binding = &remember_preset,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 0.f,
        .label = "Remember Last Preset",
        .section = "Options",
        .tooltip = "Off: the game always starts on preset 1, like other RenoDX mods.\n"
                   "On: the preset that was active when you quit is restored at the next start.",
        .is_global = true,
    },
    new renodx::utils::settings::Setting{
        .value_type = renodx::utils::settings::SettingValueType::BUTTON,
        .label = "Reset All",
        .section = "Options",
        .group = "button-line-1",
        .on_change = []() {
          renodx::utils::settings::ResetSettings();
          ApplyDerivedSettings();  // ResetSettings writes the values without the change callbacks
        },
    },
    new renodx::utils::settings::Setting{
        .value_type = renodx::utils::settings::SettingValueType::BUTTON,
        .label = "HDR Den Discord",
        .section = "Options",
        .group = "button-line-2",
        .tint = 0x5865F2,
        .on_change = []() {
          renodx::utils::platform::LaunchURL("https://discord.gg/Z7kXxw5VDR");
        },
    },
    new renodx::utils::settings::Setting{
        .value_type = renodx::utils::settings::SettingValueType::BUTTON,
        .label = "Ersh's Ko-Fi",
        .section = "Options",
        .group = "button-line-2",
        .tint = 0xFF5F5F,
        .on_change = []() {
          renodx::utils::platform::LaunchURL("https://ko-fi.com/ershin");
        },
    },
    new renodx::utils::settings::Setting{
        .value_type = renodx::utils::settings::SettingValueType::BUTTON,
        .label = "Pumbo's Ko-Fi",
        .section = "Options",
        .group = "button-line-2",
        .tint = 0xFF5F5F,
        .on_change = []() {
          renodx::utils::platform::LaunchURL("https://buymeacoffee.com/realfiloppi");
        },
    },
    new renodx::utils::settings::Setting{
        .value_type = renodx::utils::settings::SettingValueType::BUTTON,
        .label = "ShortFuse's Ko-Fi",
        .section = "Options",
        .group = "button-line-2",
        .tint = 0xFF5F5F,
        .on_change = []() {
          renodx::utils::platform::LaunchURL("https://ko-fi.com/shortfuse");
        },
    },
    new renodx::utils::settings::Setting{
        .value_type = renodx::utils::settings::SettingValueType::TEXT,
        .label = "RenoDX by ShortFuse. FFXIV mod by Ersh with a lot of help from Pumbo. Bloom controls based on work by jann-hann. GT-VBAO after Therrien et al. and Mirko Salm. Global illumination after Therrien et al. (visibility bitmask), own implementation. CORTAO by Daniel Isheden (MIT). EON BRDF by Portsmouth, Kutz, Hill. Hammon BRDF after Earl Hammon Jr. Contact shadows inspired by Bend Studio (Days Gone), own implementation. Motion blur after McGuire et al. (2012), inspired by ReBlur (4lex4nder), own implementation. Bloom pyramid after Jimenez (Call of Duty: Advanced Warfare, SIGGRAPH 2014). Proxima BRDF after Jimenez et al. (Callisto Protocol), port by ElSuicio (MIT). PsychoV and RenoDRT by ShortFuse. Prism tone mapper by Jon (MIT). Menu layout after Rat's Endfield mod (MIT).",
        .section = "About",
    },
};

inline void OnPresetOff() {
  renodx::utils::settings::UpdateSettings({
      {"ToneMapType", 0.f},
      {"ToneMapPeakNits", 203.f},
      {"ToneMapGameNits", 203.f},
      {"ToneMapUINits", 203.f},
      {"WhitePoint", 0.f},
      {"ColorGradeExposure", 1.f},
      {"ColorGradeEyeAdaptation", 100.f},
      {"ColorGradeHighlights", 50.f},
      {"ColorGradeShadows", 50.f},
      {"ColorGradeContrast", 50.f},
      {"ColorGradeSaturation", 50.f},
      {"ColorGradeHighlightSaturation", 50.f},
      {"ColorGradeBlowout", 0.f},
      {"ColorGradeFlare", 0.f},
      {"ColorGradeLUTStrength", 100.f},
      {"ColorGradeBlackFloorOffset", 0.f},
      {"FxBloom", 100.f},
      {"FxBloomMode", 0.f},
      {"ColorGradeHueShift", 0.f},
      {"FxBloomSaturation", 50.f},
      {"FxBloomThreshold", 0.f},
      {"FxBloomKnee", 0.f},
      {"FxBloomRadius", 100.f},
      {"FxVignette", 100.f},
      {"FogStrength", 100.f},
      {"FogHuePreservation", 0.f},
      {"FxSharpening", 0.f},
      {"ReactivePupils", 0.f},
      {"FxFilmGrain", 0.f},
      {"MotionBlur", 0.f},
      {"AOMode", 0.f},
      {"BRDFDiffuse", 0.f},
      {"BRDFLightsOff", 0.f},
      {"SSSEnable", 0.f},
      {"SSSPointLightsMask", 0.f},
      {"GIEnable", 0.f},
      {"GIDebug", 0.f},
      {"SSREnable", 0.f},
      {"SSRDebug", 0.f},
      {"AOResolution", 0.f},
      {"AOResolutionVanilla", 0.f},
      {"AODebug", 0.f},
      {"AOSkyOcclusionOn", 0.f},
      {"AOSkyOcclusionOnGTVBAO", 0.f},
      {"AOSkyOcclusionOnVanilla", 0.f},
  });
}

}  // namespace user_settings
