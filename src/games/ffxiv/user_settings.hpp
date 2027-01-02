/*
 * The mod's settings: the menu's setting list (keys, defaults, tooltips, visibility), the values
 * that aren't shader data (bindings of the features in addon.cpp and the modules), the values each
 * AO mode, bloom type and tone mapper keeps for itself and the settings derived from others
 * (ApplyDerivedSettings, every
 * frame and on changes). OnPresetOff holds the values of the preset "Off" (the game as without the
 * mod, where possible). Setting keys must not change: they are the users' saved values.
 */

#pragma once

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

#include "../../utils/platform.hpp"
#include "../../utils/settings.hpp"
#include "./ao/ao_full.hpp"
#include "./lighting/gi.hpp"
#include "./lighting/water_reflections.hpp"
#include "./tonemap/prism_custom.hpp"
#include "./materials/parallax.hpp"
#include "./materials/puddles.hpp"
#include "./materials/rain_light.hpp"
#include "./materials/pupils.hpp"
#include "./postprocess/dof.hpp"
#include "./postprocess/light_shafts.hpp"
#include "./postprocess/scene_finish.hpp"
#include "./core/shader_injection.hpp"
#include "./ao/sky_occlusion.hpp"

namespace user_settings {

// Values of settings whose features live in addon.cpp's hooks.
inline float remove_cutscene_letterbox = 0.f;  // Remove Cutscene Letterbox

inline const float TONE_MAP_TYPE_PSYCHOV = 2.f;
inline const float TONE_MAP_TYPE_RENODRT = 3.f;  // = renodx::draw::TONE_MAP_TYPE_RENO_DRT
inline const float TONE_MAP_TYPE_PRISM = 4.f;

inline bool IsToneMapperActive() { return shader_injection.tone_map_type >= TONE_MAP_TYPE_PSYCHOV; }
inline bool IsRenoDrt() { return shader_injection.tone_map_type == TONE_MAP_TYPE_RENODRT; }
inline bool IsPsychoV() { return shader_injection.tone_map_type == TONE_MAP_TYPE_PSYCHOV; }
inline bool IsPrism() { return shader_injection.tone_map_type == TONE_MAP_TYPE_PRISM; }

// Grading values each tone mapper keeps for itself (like AO and Bloom), so tuning one doesn't change
// the others; ApplyDerivedSettings copies the selected one's into the shared tone map fields.
// PsychoV keeps the keys of Highlights, Shadows, Contrast and Saturation from when they were shared
// (shown, disabled, under Vanilla and None too); RenoDRT keeps those of Highlight Saturation,
// Blowout, Flare and White Clip and has "...RenoDRT" keys for the four others; Prism has its own
// "Prism..." keys in Jon's units (the values of his Prism Primary Tool, 1 = neutral). LUT Strength,
// Black Floor Offset and Hue Shift: PsychoV the old keys, the others "...RenoDRT" / "...Prism", which
// also have Hue Shift White and Brightness.
// MigrateToneMapKeys fills the new keys once from the shared values.
struct ToneMapValues {
  float highlights = 1.f;
  float shadows = 1.f;
  float contrast = 1.f;
  float saturation = 1.f;
  float highlight_saturation = 1.f;
  float blowout = 0.f;  // RenoDRT: blowout, Prism: attenuation (0.5 = midpoint)
  float flare = 0.f;    // Prism: deep shadow, PsychoV: in units of game white
  float white_clip = 100.f;
  // After the tone mapper, same keys and units for all three (Vanilla and None use PsychoV's).
  float lut_strength = 1.f;
  float black_floor_offset = -0.02f;
  float hue_shift = 1.f;
  float hue_shift_white = 80.f;
  float hue_shift_brightness = 1.f;
};
inline ToneMapValues psychov_values;
inline ToneMapValues renodrt_values;
inline ToneMapValues prism_values = {.blowout = 0.5f};
inline float prism_output_gamut = 0.f;  // 0 Auto (Display P3 for HDR, BT.709 for SDR), 1 BT.709, 2 P3, 3 BT.2020, 4 off

inline ToneMapValues& ToneMapValuesFor(float type) {
  if (type == TONE_MAP_TYPE_RENODRT) return renodrt_values;
  if (type == TONE_MAP_TYPE_PRISM) return prism_values;
  return psychov_values;
}

// Before DllMain loads the presets, once per preset (a new key still missing): RenoDRT and Prism
// start with the values they shared with PsychoV before 1.15.0, Prism's converted to Jon's units.
inline void MigrateToneMapKeys() {
  for (int preset = 1; preset <= 3; ++preset) {
    const std::string section = renodx::utils::settings::global_name + "-preset" + std::to_string(preset);
    // Written clamped to the new slider's range; a hand edited value that isn't finite is skipped
    // (min / max of a NaN don't catch it when the preset loads).
    auto copy = [&section](const std::string& from, const std::string& to, float (*convert)(float), float max,
                           float min = 0.f) {
      float value = 0.f;
      float existing = 0.f;
      if (reshade::get_config_value(nullptr, section.c_str(), from.c_str(), value) && std::isfinite(value)
          && !reshade::get_config_value(nullptr, section.c_str(), to.c_str(), existing)) {
        reshade::set_config_value(nullptr, section.c_str(), to.c_str(), std::clamp(convert(value), min, max));
      }
    };
    auto same = [](float value) { return value; };
    auto from_50 = [](float value) { return value * 0.02f; };  // 0-100 with 50 = 1
    for (const char* name : {"Highlights", "Shadows", "Contrast", "Saturation"}) {
      copy(std::string("ColorGrade") + name, std::string("ColorGrade") + name + "RenoDRT", same, 100.f);
    }
    copy("ColorGradeHighlights", "PrismHighlightIntensity", from_50, 2.f);
    copy("ColorGradeShadows", "PrismShadowBrightness", from_50, 2.f);
    copy("ColorGradeContrast", "PrismContrast", from_50, 2.5f);
    copy("ColorGradeSaturation", "PrismSaturation", from_50, 2.f);
    copy("ColorGradeHighlightSaturation", "PrismHighlightSaturation", from_50, 2.f);
    // Deep Shadow's slider is the tool's: the value is its fifth power.
    copy("ColorGradeFlare", "PrismDeepShadow", [](float value) { return std::pow(std::max(value, 0.f) * 0.02f, 0.2f); }, 1.f);
    copy("ToneMapWhiteClip", "PrismWhiteClip", same, 100.f, 1.f);
    // Shared until 1.15.0 too: same units for all three.
    for (const char* suffix : {"RenoDRT", "Prism"}) {
      copy("ColorGradeLUTStrength", std::string("ColorGradeLUTStrength") + suffix, same, 100.f);
      copy("ColorGradeBlackFloorOffset", std::string("ColorGradeBlackFloorOffset") + suffix, same, 0.f, -0.1f);
      copy("ColorGradeHueShift", std::string("ColorGradeHueShift") + suffix, same, 100.f);
      copy("ColorGradeHueShiftWhite", std::string("ColorGradeHueShiftWhite") + suffix, same, 100.f, 1.f);
      copy("ColorGradeHueShiftBrightness", std::string("ColorGradeHueShiftBrightness") + suffix, same, 200.f);
    }
  }
}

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
// Debug views: only reach the shaders in the Advanced mode, Simple has no control to turn them off.
inline float ao_debug = 0.f;
inline float gi_debug = 0.f;
inline float ssr_debug = 0.f;
inline float puddle_debug = 0.f;
inline float light_shafts_debug = 0.f;
inline float remember_preset = 0.f;  // global setting: restore the last active preset at start

inline constexpr float kBloomVanilla = 0.f;
inline constexpr float kBloomPyramid = 1.f;
inline constexpr float kBloomGlare = 2.f;
inline constexpr float kBloomConvolution = 3.f;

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
inline BloomModeValues bloom_convolution_values;

inline BloomModeValues& BloomValues(float mode) {
  if (mode == kBloomPyramid) return bloom_pyramid_values;
  if (mode == kBloomGlare) return bloom_glare_values;
  if (mode == kBloomConvolution) return bloom_convolution_values;
  return bloom_vanilla_values;
}

inline void ApplyDerivedSettings() {
  const auto& tone_map = ToneMapValuesFor(shader_injection.tone_map_type);
  shader_injection.tone_map_highlights = tone_map.highlights;
  shader_injection.tone_map_shadows = tone_map.shadows;
  shader_injection.tone_map_contrast = tone_map.contrast;
  shader_injection.tone_map_saturation = tone_map.saturation;
  shader_injection.tone_map_highlight_saturation = tone_map.highlight_saturation;
  shader_injection.tone_map_blowout = tone_map.blowout;
  shader_injection.tone_map_flare = tone_map.flare;
  shader_injection.reno_drt_white_clip = tone_map.white_clip;
  shader_injection.custom_lut_strength = tone_map.lut_strength;
  shader_injection.custom_black_floor_offset = tone_map.black_floor_offset;
  shader_injection.custom_hue_shift = tone_map.hue_shift;
  shader_injection.custom_hue_shift_white = tone_map.hue_shift_white;
  shader_injection.custom_hue_shift_brightness = tone_map.hue_shift_brightness;
  if (prism_output_gamut == 0.f) {
    shader_injection.custom_prism_output_gamut = (IsHdrDisplay() ? 2.f : 1.f);
  } else {
    shader_injection.custom_prism_output_gamut = (prism_output_gamut == 4.f ? 0.f : prism_output_gamut);
  }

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
  const bool show_debug = IsAdvancedMode();
  shader_injection.custom_ao_debug = (show_debug ? ao_debug : 0.f);
  shader_injection.custom_gi_debug = (show_debug ? gi_debug : 0.f);
  light_shafts::debug_view = (show_debug ? light_shafts_debug : 0.f);
  shader_injection.custom_ssr_debug = (show_debug ? ssr_debug : 0.f);
  const bool has_debug_mask =
      puddle_debug == puddles::SNOW_DEBUG_VIEW ? puddles::SnowEnabled() : puddles::PuddlesEnabled();
  shader_injection.custom_puddle_debug = ((show_debug && has_debug_mask) ? puddle_debug : 0.f);
  shader_injection.custom_brdf_diffuse = (show_debug && brdf_lights_off != 0.f) ? 4.f : std::min(brdf_diffuse, 3.f);
  if (sss_point_lights == 0.f) {
    shader_injection.custom_sss_point_lights = 0.f;
  } else {
    shader_injection.custom_sss_point_lights = ((show_debug && sss_point_lights_mask != 0.f) ? 2.f : 1.f);
  }
  prism_custom::Apply(prism_values.blowout);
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

// One setting per tone mapper on the same slider (like BloomModeSetting): shown while its type is
// selected, PsychoV's also under Vanilla and None (disabled there, as before).
inline renodx::utils::settings::Setting* ToneMapTypeSetting(float type, renodx::utils::settings::Setting setting) {
  setting.is_visible = [type, visible = setting.is_visible]() {
    const float active = shader_injection.tone_map_type;
    return (active == type || (type == TONE_MAP_TYPE_PSYCHOV && active < TONE_MAP_TYPE_PSYCHOV)) && visible();
  };
  setting.on_change_value = [](float, float) { ApplyDerivedSettings(); };
  return new renodx::utils::settings::Setting(std::move(setting));
}

// Highlights, Shadows, Contrast and Saturation of PsychoV and RenoDRT (50 = neutral).
inline renodx::utils::settings::Setting* ToneMapGradingSetting(float type, const char* name, float ToneMapValues::*value,
                                                               const char* tooltip = "") {
  return ToneMapTypeSetting(type, {
      .key = std::string("ColorGrade") + name + (type == TONE_MAP_TYPE_RENODRT ? "RenoDRT" : ""),
      .binding = &(ToneMapValuesFor(type).*value),
      .default_value = 50.f,
      .label = name,
      .section = "Color Grading",
      .tooltip = tooltip,
      .max = 100.f,
      .is_enabled = &IsToneMapperActive,
      .parse = [](float slider) { return slider * 0.02f; },
  });
}

// Prism's sliders in Jon's units (as in his Prism Primary Tool, so its values can be typed in or
// imported 1:1).
inline renodx::utils::settings::Setting* PrismSetting(renodx::utils::settings::Setting setting) {
  if (setting.value_type == renodx::utils::settings::SettingValueType::FLOAT) {
    setting.format = (setting.max <= 1.f ? "%.3f" : "%.2f");
  }
  return ToneMapTypeSetting(TONE_MAP_TYPE_PRISM, std::move(setting));
}

// A slider every tone mapper has, in the same units: PsychoV keeps the key (also for Vanilla and
// None), RenoDRT and Prism add their name to it.
inline renodx::utils::settings::Setting* ToneMapperValueSetting(float type, float ToneMapValues::*value,
                                                                renodx::utils::settings::Setting setting) {
  if (type == TONE_MAP_TYPE_RENODRT) {
    setting.key += "RenoDRT";
  } else if (type == TONE_MAP_TYPE_PRISM) {
    setting.key += "Prism";
  }
  setting.binding = &(ToneMapValuesFor(type).*value);
  return ToneMapTypeSetting(type, std::move(setting));
}

inline renodx::utils::settings::Setting* LutStrengthSetting(float type) {
  return ToneMapperValueSetting(type, &ToneMapValues::lut_strength, {
      .key = "ColorGradeLUTStrength",
      .default_value = 100.f,
      .label = "LUT Strength",
      .section = "Color Grading",
      .tooltip = "Strength of the game's color grading LUT and filters.",
      .max = 100.f,
      .is_enabled = []() { return shader_injection.tone_map_type >= 1; },
      .parse = [](float value) { return value * 0.01f; },
      .is_visible = &IsAdvancedMode,
  });
}

inline renodx::utils::settings::Setting* BlackFloorOffsetSetting(float type) {
  return ToneMapperValueSetting(type, &ToneMapValues::black_floor_offset, {
      .key = "ColorGradeBlackFloorOffset",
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
  });
}

inline renodx::utils::settings::Setting* HueShiftSetting(float type) {
  return ToneMapperValueSetting(type, &ToneMapValues::hue_shift, {
      .key = "ColorGradeHueShift",
      .default_value = 100.f,
      .label = "Hue Shift",
      .section = "Color Grading",
      .tooltip = "Color of lights the game clips. Its clip shifts their hue and pales them\n"
                 "(purple neon turns pale pink). 100 = hue and saturation like SDR where the game clips,\n"
                 "0 = the light's own color. Brightness stays HDR; unclipped colors are untouched.\n"
                 "PsychoV shifts only the hue, before its tone curve.\n"
                 "Off with the tone mapper None, which shows the game's signal untouched.",
      .max = 100.f,
      .is_enabled = []() { return shader_injection.tone_map_type >= 2; },
      .parse = [](float value) { return value * 0.01f; },
      .is_visible = &IsAdvancedMode,
  });
}

inline renodx::utils::settings::Setting* HueShiftWhiteSetting(float type) {
  return ToneMapperValueSetting(type, &ToneMapValues::hue_shift_white, {
      .key = "ColorGradeHueShiftWhite",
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
  });
}

inline renodx::utils::settings::Setting* HueShiftBrightnessSetting(float type) {
  return ToneMapperValueSetting(type, &ToneMapValues::hue_shift_brightness, {
      .key = "ColorGradeHueShiftBrightness",
      .default_value = 100.f,
      .label = "Hue Shift Brightness",
      .section = "Color Grading",
      .tooltip = "How much brighter a light gets for the color Hue Shift takes away. Saturated colors look\n"
                 "brighter than they measure, so a paled light needs some more to look as bright.\n"
                 "0 = same lightness as the tone mapper's color.",
      .max = 200.f,
      .is_enabled = []() { return shader_injection.tone_map_type >= 2 && shader_injection.custom_hue_shift > 0.f; },
      .parse = [](float value) { return value * 0.01f; },
      .is_visible = &IsAdvancedMode,
  });
}

inline renodx::utils::settings::Setting* BloomModeSetting(float mode, renodx::utils::settings::Setting setting) {
  if (mode == kBloomPyramid) {
    setting.key += "Pyramid";
  } else if (mode == kBloomGlare && setting.key != "FxBloomGlareStrength" && setting.key != "FxBloomGlareLength") {
    setting.key += "Glare";
  } else if (mode == kBloomConvolution) {
    setting.key += "Convolution";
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

inline renodx::utils::settings::Setting* BloomGlareSetting(float mode) {
  return BloomModeSetting(mode, {
      .key = "FxBloomGlareStrength",
      .binding = &BloomValues(mode).glare,
      .default_value = 50.f,
      .label = "Glare",
      .section = "Bloom",
      .tooltip = (mode == kBloomGlare ? "Strength of the star rays of very bright lights. 0 = only the glow."
                                      : "Strength of the stars of very bright lights (rays and a faint colored ring).\n"
                                        "0 = only the glow, and the convolution is skipped."),
      .max = 100.f,
      .parse = [](float value) { return value * 0.01f; },
  });
}

inline renodx::utils::settings::Setting* BloomGlareLengthSetting(float mode) {
  return BloomModeSetting(mode, {
      .key = "FxBloomGlareLength",
      .binding = &BloomValues(mode).glare_length,
      .default_value = 100.f,
      .label = "Glare Length",
      .section = "Bloom",
      .tooltip = "Length of the star rays. 100 = default.",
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
  return sky_occlusion::point_light_pack_loaded
         && (shader_injection.custom_ao_mode == ao_full::kModeCortao || shader_injection.custom_ao_resolution != 0.f);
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
                 "Needs full resolution AO (CORTAO, or Vanilla / GT-VBAO with Resolution Full) and\n"
                 "renodx\\ffxiv-point-lights.pak (without it, vanilla local lights would darken under cover).",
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

// The button "Author's Choice": Tom's own preset. Only the modes it uses (PsychoV, Convolution, CORTAO), the others keep
// their values. Left to the user: brightness, letterbox, ReShade Before UI and the global settings. The qualities of
// CORTAO, SSR and GI are middle ones instead of Tom's, they depend on the GPU.
inline void ApplyAuthorsChoice() {
  const bool complete = renodx::utils::settings::UpdateSettings({
      {"ToneMapType", 2.f},
      {"WhitePoint", 1.f},
      {"ColorGradeEyeAdaptation", 0.f},
      {"ColorGradeExposure", 1.f},
      {"PsychoVMidtones", 50.f},
      {"PsychoVFlare", 0.f},
      {"PsychoVConeBleach", 0.f},
      {"ColorGradeHighlights", 50.f},
      {"ColorGradeShadows", 50.f},
      {"ColorGradeContrast", 50.f},
      {"ColorGradeSaturation", 50.f},
      {"ColorGradeLUTStrength", 100.f},
      {"ColorGradeBlackFloorOffset", 0.f},
      {"ColorGradeHueShift", 100.f},
      {"FxVignette", 0.f},
      {"FxSharpening", 0.f},
      {"FxFilmGrain", 20.f},
      {"FxBloomMode", 3.f},
      {"FxBloomConvolution", 130.f},
      {"FxBloomGlareStrengthConvolution", 70.f},
      {"FxBloomGlareLengthConvolution", 40.f},
      {"FxBloomSaturationConvolution", 50.f},
      {"FxBloomThresholdConvolution", 0.f},
      {"FxBloomKneeConvolution", 0.f},
      {"FxBloomRadiusConvolution", 100.f},
      {"FogStrength", 100.f},
      {"FogHuePreservation", 20.f},
      {"DepthOfField", 1.f},
      {"DepthOfFieldSize", 400.f},
      {"DepthOfFieldLens", 0.f},
      {"DepthOfFieldFullResolution", 1.f},
      {"MotionBlur", 1.f},
      {"MotionBlurCamera", 0.f},
      {"MotionBlurObject", 100.f},
      {"MotionBlurShutter", 60.f},
      {"MotionBlurQuality", 1.f},
      {"AOMode", 2.f},
      {"AOQuality", 2.f},
      {"AOStrength", 100.f},
      {"AORadius", 80.f},
      {"AOSkyOcclusionOn", 1.f},
      {"AOSkyOcclusionStrength", 30.f},
      {"AOSkyOcclusionRange", 1024.f},
      {"AOSkyOcclusionQuality", 1.f},
      {"AOBackfaceBoost", 0.f},
      {"AOSlopeCompensation", 1.f},
      {"AOMultiBounce", 1.f},
      {"AOBentNormals", 1.f},
      {"AOSpecularOcclusion", 1.f},
      {"AODebug", 0.f},
      {"BRDFDiffuse", 3.f},
      {"BRDFLightsOff", 0.f},
      {"PointLightSpecular", 0.f},
      {"PointLightSpecularScope", 0.f},
      {"SSSEnable", 1.f},
      {"SSSLength", 0.5f},
      {"SSSThickness", 0.2f},
      {"SSSStrength", 50.f},
      {"SSSPointLights", 1.f},
      {"SSSPointLightsMask", 0.f},
      {"LightShafts", 20.f},
      {"LightShaftsDebug", 0.f},
      {"ParallaxImproved", 1.f},
      {"ParallaxDepth", 100.f},
      {"ParallaxShadows", 1.f},
      {"ParallaxShadowStrength", 100.f},
      {"GIEnable", 1.f},
      {"GIStrength", 200.f},
      {"GIRadius", 4.f},
      {"GIQuality", 1.f},
      {"GIThicknessMode", 0.f},
      {"GIDebug", 0.f},
      {"SSREnable", 1.f},
      {"SSRStrength", 100.f},
      {"SSRQuality", 1.f},
      {"SSRMaxRoughness", 65.f},
      {"SSRFastRoughRays", 0.f},
      {"SSRDebug", 0.f},
      {"WaterReflections", 1.f},
      {"WaterReflectionSharpness", 75.f},
      {"WaterReflectionFullResolution", 1.f},
      {"WaterReflectionWaves", 50.f},
      {"WaterReflectionSky", 100.f},
      {"WaterReflectionRipples", 100.f},
      {"RainPuddles", 1.f},
      {"RainPuddleAmount", 30.f},
      {"RainPuddleSize", 3.f},
      {"RainRipples", 50.f},
      {"RainDryUnderCover", 1.f},
      {"RainPuddleDebug", 0.f},
      {"RainLight", 200.f},
      {"SnowCover", 1.f},
      {"SnowAmount", 100.f},
      {"WeatherFollowRelief", 70.f},
      {"ReactivePupils", 1.f},
      {"PupilStrength", 50.f},
  });
  if (!complete) {
    reshade::log::message(reshade::log::level::warning, "ffxiv: Author's Choice: a setting of the list doesn't exist");
  }
  ApplyDerivedSettings();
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
                   "Hidden sliders keep their values, debug views are off in Simple.",
        .labels = {"Simple", "Advanced"},
        .on_change_value = [](float, float) { ApplyDerivedSettings(); },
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
                   "Prism: Jon's tone mapper (Prism 1.1.1), per channel in its own primaries with 3-matrix\n"
                   "midpoint attenuation and its own grading controls (from his Prism Primary Tool).\n"
                   "Each tone mapper keeps its own grading settings.",
        .labels = {"Vanilla", "None", "PsychoV", "RenoDRT", "Prism"},
        .on_change_value = [](float, float) { ApplyDerivedSettings(); },
    },
    PrismSetting({
        .key = "PrismPrimaries",
        .binding = &shader_injection.custom_prism_primaries,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 0.f,
        .label = "Prism Primaries",
        .section = "Tone Mapping",
        .tooltip = "Prism's working primaries (the basis its shoulder runs in, per channel).\n"
                   "BT.2020: neutral; Hue Shift at 100 (default) pales bright neon like in SDR.\n"
                   "High Integration: Jon's primaries for very wide colors (suggested by Jon for FFXIV).\n"
                   "Prism Default: Prism 1.1.1's primaries (BT.709 target, filmic hue flight).\n"
                   "Custom 1 / 2: your own, made in Jon's Prism Primary Tool (Copy HLSL, then paste below);\n"
                   "two slots to compare in game.",
        .labels = {"BT.2020", "High Integration", "Prism Default", "Custom 1", "Custom 2"},
    }),
    new renodx::utils::settings::Setting{
        .value_type = renodx::utils::settings::SettingValueType::CUSTOM,
        .label = "Save Scene EXR, Open Prism Tool, Copy HLSL",  // not shown, for the menu's search
        .section = "Tone Mapping",
        .on_change = []() { ApplyDerivedSettings(); },
        .on_draw = []() { return prism_custom::Draw(); },  // true: the tool's grading was applied (saved)
        .is_visible = []() { return IsPrism() && prism_custom::ActiveSlot() != nullptr; },
    },
    PrismSetting({
        .key = "PrismAttenuation",
        .binding = &prism_values.blowout,
        .default_value = 0.5f,
        .label = "Attenuation",
        .section = "Tone Mapping",
        .tooltip = "Prism 1.1 highlight chroma attenuation (interpolates between low, mid and high inset\n"
                   "matrices). 0.50 = midpoint (authored primaries), lower keeps saturated highlights,\n"
                   "higher desaturates bright highlights towards white more strongly.",
        .max = 1.f,
    }),
    PrismSetting({
        .key = "PrismShoulder",
        .binding = &shader_injection.custom_prism_shoulder,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 1.f,
        .label = "Shoulder",
        .section = "Tone Mapping",
        .tooltip = "Prism's highlight shoulder. Reinhard: smoother gradients (Prism's default).\n"
                   "Rolloff: Musa's C-infinity rolloff, keeps more brightness (Compression).",
        .labels = {"Rolloff", "Reinhard"},
        .is_visible = &IsAdvancedMode,
    }),
    PrismSetting({
        .key = "PrismCompression",
        .binding = &shader_injection.custom_prism_compression,
        .default_value = 1.5f,
        .label = "Compression",
        .section = "Tone Mapping",
        .tooltip = "Rolloff shoulder: how strongly highlights are compressed towards the peak.",
        .min = 1.f,
        .max = 10.f,
        .is_visible = []() { return IsAdvancedMode() && shader_injection.custom_prism_shoulder == 0.f; },
    }),
    PrismSetting({
        .key = "PrismWhiteClip",
        .binding = &prism_values.white_clip,
        .default_value = 100.f,
        .label = "White Clip",
        .section = "Tone Mapping",
        .tooltip = "Scene brightness (relative to game white) that reaches peak brightness. Never below\n"
                   "Peak Brightness / Game Brightness (1000 / 203 = 4.9), lower values act like that.",
        .min = 1.f,
        .max = 100.f,
        .is_visible = &IsAdvancedMode,
    }),
    PrismSetting({
        .key = "PrismInputGamut",
        .binding = &shader_injection.custom_prism_input_gamut,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 2.f,
        .label = "Input Gamut",
        .section = "Tone Mapping",
        .tooltip = "Pulls colors outside this gamut towards gray (at their luminance) before Prism.\n"
                   "CIE Locus: only colors outside visible light. BT.709 is Prism's default.",
        .labels = {"Off", "CIE Locus", "BT.709", "Display P3", "BT.2020"},
        .is_visible = &IsAdvancedMode,
    }),
    PrismSetting({
        .key = "PrismOutputGamut",
        .binding = &prism_output_gamut,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 0.f,
        .label = "Output Gamut",
        .section = "Tone Mapping",
        .tooltip = "The gamut Prism keeps its colors in (saturation limits and the final clip).\n"
                   "Auto: Display P3 with Windows HDR on, BT.709 off (the mod's choice before Prism 1.0).\n"
                   "Jon recommends BT.709 primaries for most games; wider than Display P3 is rarely\n"
                   "shown properly by displays.",
        .labels = {"Auto", "BT.709", "Display P3", "BT.2020", "Off"},
        .is_visible = &IsAdvancedMode,
    }),
    PrismSetting({
        .key = "PrismGamutGuard",
        .binding = &shader_injection.custom_prism_gamut_guard,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 1.f,
        .label = "Gamut Expansion Guard",
        .section = "Tone Mapping",
        .tooltip = "Where the grading would push colors out of the gamut (shadows mostly), blends towards\n"
                   "a luminance only adjustment instead of smearing the color.",
        .is_visible = &IsAdvancedMode,
    }),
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
    ToneMapTypeSetting(TONE_MAP_TYPE_RENODRT, {
        .key = "ToneMapWhiteClip",
        .binding = &renodrt_values.white_clip,
        .default_value = 100.f,
        .label = "White Clip",
        .section = "Tone Mapping",
        .tooltip = "Scene brightness (relative to game white) that reaches peak brightness.\n"
                   "Lower: highlights reach the peak sooner and look brighter. RenoDRT never goes below\n"
                   "Peak Brightness / Game Brightness (1000 / 203 = 4.9), lower values act like that.",
        .min = 1.f,
        .max = 100.f,
        .is_visible = &IsAdvancedMode,
    }),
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
        .label = "Auto Exposure",
        .section = "Color Grading",
        .tooltip = "The game's auto exposure (eye adaptation): how much it brightens the image when the\n"
                   "view gets darker (e.g. looking at the night sky, which lifts the blacks to gray).\n"
                   "100 = vanilla, 0 = the exposure stays at the game's lowest (1.0 in most places).\n"
                   "Bloom and effects follow it; Reactive Pupils keep reacting to the vanilla exposure.\n"
                   "At low values set Black Floor Offset to 0, or dark areas get too dark.",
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
    ToneMapGradingSetting(TONE_MAP_TYPE_PSYCHOV, "Highlights", &ToneMapValues::highlights),
    ToneMapGradingSetting(TONE_MAP_TYPE_PSYCHOV, "Shadows", &ToneMapValues::shadows),
    ToneMapGradingSetting(TONE_MAP_TYPE_PSYCHOV, "Contrast", &ToneMapValues::contrast,
                          "50 = neutral. PsychoV: cone response (50 = vanilla contrast)."),
    ToneMapGradingSetting(TONE_MAP_TYPE_PSYCHOV, "Saturation", &ToneMapValues::saturation),
    ToneMapTypeSetting(TONE_MAP_TYPE_PSYCHOV, {
        .key = "PsychoVMidtones",
        .binding = &shader_injection.custom_psychov_midtones,
        .default_value = 50.f,
        .label = "Midtones",
        .section = "Color Grading",
        .tooltip = "Contrast around mid gray: higher makes shadows darker and highlights brighter. 50 = neutral.",
        .max = 100.f,
        .parse = [](float value) { return value * 0.02f; },
        .is_visible = []() { return IsPsychoV() && IsAdvancedMode(); },
    }),
    ToneMapTypeSetting(TONE_MAP_TYPE_PSYCHOV, {
        .key = "PsychoVFlare",
        .binding = &psychov_values.flare,
        .default_value = 0.f,
        .label = "Flare",
        .section = "Color Grading",
        .tooltip = "Deepens the darkest shadows, mid gray stays. 0 = off, about 28 matches a 2.2 screen.",
        .max = 100.f,
        .parse = [](float value) { return value * 0.0002f; },
        .is_visible = []() { return IsPsychoV() && IsAdvancedMode(); },
    }),
    ToneMapTypeSetting(TONE_MAP_TYPE_PSYCHOV, {
        .key = "PsychoVConeBleach",
        .binding = &shader_injection.custom_psychov_bleach,
        .default_value = 0.f,
        .label = "Cone Bleach",
        .section = "Color Grading",
        .tooltip = "Very bright colors shift like for a dazzled eye (fire turns more yellow). 0 = off.",
        .max = 100.f,
        .parse = [](float value) { return value * 0.01f; },
        .is_visible = []() { return IsPsychoV() && IsAdvancedMode(); },
    }),
    ToneMapGradingSetting(TONE_MAP_TYPE_RENODRT, "Highlights", &ToneMapValues::highlights),
    ToneMapGradingSetting(TONE_MAP_TYPE_RENODRT, "Shadows", &ToneMapValues::shadows),
    ToneMapGradingSetting(TONE_MAP_TYPE_RENODRT, "Contrast", &ToneMapValues::contrast, "50 = neutral."),
    ToneMapGradingSetting(TONE_MAP_TYPE_RENODRT, "Saturation", &ToneMapValues::saturation),
    ToneMapTypeSetting(TONE_MAP_TYPE_RENODRT, {
        .key = "ColorGradeHighlightSaturation",
        .binding = &renodrt_values.highlight_saturation,
        .default_value = 50.f,
        .label = "Highlight Saturation",
        .section = "Color Grading",
        .tooltip = "Adds or removes color in highlights. 50 = neutral.",
        .max = 100.f,
        .parse = [](float value) { return value * 0.02f; },
    }),
    ToneMapTypeSetting(TONE_MAP_TYPE_RENODRT, {
        .key = "ColorGradeBlowout",
        .binding = &renodrt_values.blowout,
        .default_value = 0.f,
        .label = "Blowout",
        .section = "Color Grading",
        .tooltip = "Desaturates very bright highlights towards white, like overexposure.",
        .max = 100.f,
        .parse = [](float value) { return value * 0.01f; },
    }),
    ToneMapTypeSetting(TONE_MAP_TYPE_RENODRT, {
        .key = "ColorGradeFlare",
        .binding = &renodrt_values.flare,
        .default_value = 0.f,
        .label = "Flare",
        .section = "Color Grading",
        .tooltip = "Flare/glare compensation, deepens the darkest shadows.",
        .max = 100.f,
        .parse = [](float value) { return value * 0.02f; },
    }),
    PrismSetting({
        .key = "PrismHighlightIntensity",
        .binding = &prism_values.highlights,
        .default_value = 1.f,
        .label = "Highlight Intensity",
        .section = "Color Grading",
        .tooltip = "Brightens or darkens highlights, from one stop above the anchor. 1 = neutral.",
        .max = 2.f,
    }),
    PrismSetting({
        .key = "PrismHighlightDefinition",
        .binding = &shader_injection.custom_prism_highlight_definition,
        .default_value = 1.f,
        .label = "Highlight Definition",
        .section = "Color Grading",
        .tooltip = "Broad contrast within the highlights. 1 = neutral.",
        .max = 2.5f,
        .is_visible = &IsAdvancedMode,
    }),
    PrismSetting({
        .key = "PrismContrast",
        .binding = &prism_values.contrast,
        .default_value = 1.f,
        .label = "Contrast",
        .section = "Color Grading",
        .tooltip = "Contrast around the anchor (mid gray). 1 = neutral.",
        .max = 2.5f,
    }),
    PrismSetting({
        .key = "PrismContrastFunction",
        .binding = &shader_injection.custom_prism_contrast_function,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 1.f,
        .label = "Contrast Function",
        .section = "Color Grading",
        .tooltip = "POW: a power curve around the anchor (Prism's default).\n"
                   "Anchored: C-infinity tonal grading with a bounded highlight response.",
        .labels = {"Anchored", "POW"},
        .is_visible = &IsAdvancedMode,
    }),
    PrismSetting({
        .key = "PrismShadowSoftness",
        .binding = &shader_injection.custom_prism_shadow_softness,
        .default_value = 1.f,
        .label = "Shadow Softness",
        .section = "Color Grading",
        .tooltip = "Broad contrast within the shadows. 1 = neutral, lower lifts them softly.",
        .max = 2.5f,
        .is_visible = &IsAdvancedMode,
    }),
    PrismSetting({
        .key = "PrismShadowBrightness",
        .binding = &prism_values.shadows,
        .default_value = 1.f,
        .label = "Shadow Brightness",
        .section = "Color Grading",
        .tooltip = "Brightens or darkens shadows, from one stop below the anchor. 1 = neutral.",
        .max = 2.f,
    }),
    PrismSetting({
        .key = "PrismDeepShadow",
        .binding = &prism_values.flare,
        .default_value = 0.f,
        .label = "Deep Shadow",
        .section = "Color Grading",
        .tooltip = "Deepens the darkest shadows (flare compensation). As in Jon's tool, the effect is\n"
                   "this value to the fifth power.",
        .max = 1.f,
        .parse = [](float value) { return value * value * value * value * value; },
    }),
    PrismSetting({
        .key = "PrismSaturation",
        .binding = &prism_values.saturation,
        .default_value = 1.f,
        .label = "Saturation",
        .section = "Color Grading",
        .tooltip = "1 = neutral. Gamut aware: colors don't clip however far it goes.",
        .max = 2.f,
    }),
    PrismSetting({
        .key = "PrismHighlightSaturation",
        .binding = &prism_values.highlight_saturation,
        .default_value = 1.f,
        .label = "Highlight Saturation",
        .section = "Color Grading",
        .tooltip = "Adds or removes color in highlights. 1 = neutral.",
        .max = 2.f,
    }),
    PrismSetting({
        .key = "PrismAnchorIn",
        .binding = &shader_injection.custom_prism_anchor_in,
        .default_value = 0.18f,
        .label = "Anchor In",
        .section = "Color Grading",
        .tooltip = "Scene value Prism's grading pivots around (mid gray). 0.18 = neutral.",
        .min = 0.01f,
        .max = 1.f,
        .is_visible = &IsAdvancedMode,
    }),
    PrismSetting({
        .key = "PrismAnchorOut",
        .binding = &shader_injection.custom_prism_anchor_out,
        .default_value = 0.18f,
        .label = "Anchor Out",
        .section = "Color Grading",
        .tooltip = "Where Anchor In ends up. Lower than Anchor In darkens the midtones.",
        .min = 0.01f,
        .max = 1.f,
        .is_visible = &IsAdvancedMode,
    }),
    LutStrengthSetting(TONE_MAP_TYPE_PSYCHOV),
    LutStrengthSetting(TONE_MAP_TYPE_RENODRT),
    LutStrengthSetting(TONE_MAP_TYPE_PRISM),
    BlackFloorOffsetSetting(TONE_MAP_TYPE_PSYCHOV),
    BlackFloorOffsetSetting(TONE_MAP_TYPE_RENODRT),
    BlackFloorOffsetSetting(TONE_MAP_TYPE_PRISM),
    HueShiftSetting(TONE_MAP_TYPE_PSYCHOV),
    HueShiftSetting(TONE_MAP_TYPE_RENODRT),
    HueShiftSetting(TONE_MAP_TYPE_PRISM),
    HueShiftWhiteSetting(TONE_MAP_TYPE_RENODRT),
    HueShiftWhiteSetting(TONE_MAP_TYPE_PRISM),
    HueShiftBrightnessSetting(TONE_MAP_TYPE_RENODRT),
    HueShiftBrightnessSetting(TONE_MAP_TYPE_PRISM),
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
                   "Convolution: like Glare, but the stars are convolved by FFT: smooth rays and a faint\n"
                   "colored ring around very bright lights. Costs a bit more GPU time than Glare.\n"
                   "All use the game's threshold. Each type keeps its own settings below.",
        .labels = {"Vanilla", "Pyramid", "Glare", "Convolution"},
        .on_change_value = [](float, float) { ApplyDerivedSettings(); },
    },
    BloomStrengthSetting(kBloomVanilla),
    BloomStrengthSetting(kBloomPyramid),
    BloomStrengthSetting(kBloomGlare),
    BloomStrengthSetting(kBloomConvolution),
    BloomGlareSetting(kBloomGlare),
    BloomGlareSetting(kBloomConvolution),
    BloomGlareLengthSetting(kBloomGlare),
    BloomGlareLengthSetting(kBloomConvolution),
    BloomSaturationSetting(kBloomVanilla),
    BloomSaturationSetting(kBloomPyramid),
    BloomSaturationSetting(kBloomGlare),
    BloomSaturationSetting(kBloomConvolution),
    BloomThresholdSetting(kBloomVanilla),
    BloomThresholdSetting(kBloomPyramid),
    BloomThresholdSetting(kBloomGlare),
    BloomThresholdSetting(kBloomConvolution),
    BloomKneeSetting(kBloomVanilla),
    BloomKneeSetting(kBloomPyramid),
    BloomKneeSetting(kBloomGlare),
    BloomKneeSetting(kBloomConvolution),
    BloomRadiusSetting(kBloomVanilla),
    BloomRadiusSetting(kBloomPyramid),
    BloomRadiusSetting(kBloomGlare),
    BloomRadiusSetting(kBloomConvolution),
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
        .key = "DepthOfField",
        .binding = &dof::setting_type,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 0.f,
        .label = "Depth of Field",
        .section = "Depth of Field",
        .tooltip = "How cutscenes and the group pose blur what is out of focus (with the game's depth of field on).\n"
                   "Vanilla: the game's blur.\n"
                   "Bokeh: discs like a lens, in HDR: lamps and the sun keep their light and become bright discs\n"
                   "(after Jimenez, Call of Duty: Advanced Warfare, own implementation).",
        .labels = {"Vanilla", "Bokeh"},
    },
    new renodx::utils::settings::Setting{
        .key = "DepthOfFieldSize",
        .binding = &dof::setting_size,
        .default_value = 100.f,
        .label = "Bokeh Size",
        .section = "Depth of Field",
        .tooltip = "Size of the discs. 100 = as wide as the game's blur.",
        .min = 50.f,
        .max = 1000.f,
        .format = "%.0f%%",
        .is_enabled = []() { return dof::setting_type != 0.f; },
    },
    new renodx::utils::settings::Setting{
        .key = "DepthOfFieldLens",
        .binding = &dof::setting_shape,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 0.f,
        .label = "Lens Shape",
        .section = "Depth of Field",
        .tooltip = "Shape of the discs, best seen on lamps.\n"
                   "Circle: an ordinary lens.\n"
                   "Anamorphic Oval: upright ovals like in widescreen films, half as wide as high.\n"
                   "Ring: rings with a dark middle, like a mirror telephoto lens. Blurred edges look doubled.",
        .labels = {"Circle", "Anamorphic Oval", "Ring"},
        .is_enabled = []() { return dof::setting_type != 0.f; },
    },
    new renodx::utils::settings::Setting{
        .key = "DepthOfFieldFullResolution",
        .binding = &dof::setting_full_resolution,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 1.f,
        .label = "Full Resolution Edges",
        .section = "Depth of Field",
        .tooltip = "Cutscenes, Vanilla and Bokeh: decides for every pixel how blurred it is instead of for every fourth.\n"
                   "Without it characters in front of a blurred background have jagged edges. Off = vanilla.",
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
        .tooltip = "Blur of things moving on their own (characters, mounts, NPCs, animations), by how fast they move\n"
                   "on screen: a character the camera follows stays sharp, its swinging arms or weapon blur.",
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
        .default_value = 0.f,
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
        .key = "AOThicknessMode",
        .binding = &shader_injection.custom_ao_thickness_mode,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 1.f,
        .label = "Thickness Mode",
        .section = "Ambient Occlusion",
        .tooltip = "GT-VBAO: Auto gives every occluder its own thickness from its extent on screen (thin posts and\n"
                   "leaves let light through behind them, walls stay solid). Fixed uses one thickness for all.\n"
                   "Auto costs about 2 ms more at 3440x1440 (GT-VBAO Full). Auto lets grass and bushes pass part of the\n"
                   "light (half behind one, a quarter behind more); Auto, Solid Foliage treats them like everything else.",
        .labels = {"Auto", "Fixed", "Auto, Solid Foliage"},
        .is_visible = []() { return IsAoModeAdvanced(ao_full::kModeGtvbao); },
    },
    new renodx::utils::settings::Setting{
        .key = "AOThickness",
        .binding = &shader_injection.custom_ao_thickness,
        .default_value = 20.f,
        .label = "Thickness",
        .section = "Ambient Occlusion",
        .tooltip = "GT-VBAO (Fixed): assumed thickness of objects, relative to the radius. Lower: more light behind thin objects.",
        .min = 5.f,
        .max = 200.f,
        .parse = [](float value) { return value * 0.01f; },
        .is_visible = []() {
          return IsAoModeAdvanced(ao_full::kModeGtvbao) && shader_injection.custom_ao_thickness_mode == 1.f;
        },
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
    new renodx::utils::settings::Setting{
        .key = "AOMultiBounce",
        .binding = &shader_injection.custom_ao_multi_bounce,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 0.f,
        .label = "Multi-Bounce AO",
        .section = "Ambient Occlusion",
        .tooltip = "Jimenez et al. (2016) multi-bounce diffuse AO: uses each surface's color so bright\n"
                   "and saturated corners stay lighter and richer instead of turning muddy gray.\n"
                   "Specular occlusion stays separate. Always covers the world (terrain, buildings,\n"
                   "props); when renodx\\ffxiv-materials.pak is installed, also blends characters and\n"
                   "objects from the game's built-in colored-AO power curve toward Jimenez multi-bounce\n"
                   "(which can read slightly darker on mid-albedo shadows).",
    },
    new renodx::utils::settings::Setting{
        .key = "AOBentNormals",
        .binding = &shader_injection.custom_ao_bent_normals,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 0.f,
        .label = "Bent Normals",
        .section = "Ambient Occlusion",
        .tooltip = "Samples ambient light (spherical harmonics probes) and bends rough cubemap\n"
                   "reflections (scaled by roughness^2) along the average unoccluded direction instead\n"
                   "of the flat surface normal, so corners, overhangs and niches pick up the color of\n"
                   "the open light around them. Always covers the world; also covers characters and\n"
                   "objects when renodx\\ffxiv-materials.pak is installed. Requires CORTAO or GT-VBAO Full.",
        .is_enabled = &ao_full::BentNormalsSupported,
    },
    new renodx::utils::settings::Setting{
        .key = "AOSpecularOcclusion",
        .binding = &shader_injection.custom_ao_specular_occlusion,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 0.f,
        .label = "Specular Occlusion",
        .section = "Ambient Occlusion",
        .tooltip = "Cone-based specular occlusion (bent normal + roughness) on cubemap reflections:\n"
                   "keeps smooth reflections bright when pointing out into open space and darkens them\n"
                   "when pointing into occluded corners or walls, reducing cubemap light leaking.\n"
                   "Always covers the world (SSR hits keep their own roughness-based occlusion); also\n"
                   "covers characters and objects when renodx\\ffxiv-materials.pak is installed.\n"
                   "Requires CORTAO or GT-VBAO Full.",
        .is_enabled = &ao_full::BentNormalsSupported,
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
        .binding = &ao_debug,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 0.f,
        .label = "Debug View",
        .section = "Ambient Occlusion",
        .tooltip = "Shows the ambient occlusion instead of the image.\n"
                   "AO: Half after the game's denoiser, Full the mod's final full res result.\n"
                   "Bent Normals (Full, CORTAO / GT-VBAO): filtered view-space bent normal as RGB.",
        .labels = {"Off", "AO", "Bent Normals"},
        .on_change_value = [](float, float) { ApplyDerivedSettings(); },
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
        .default_value = 0.f,
        .label = "Diffuse BRDF",
        .section = "Lighting",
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
        .section = "Lighting",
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
        .section = "Lighting",
        .tooltip = "Proxima: softens the hard edge where light turns into self shadow (low poly faceting).",
        .max = 100.f,
        .parse = [](float value) { return value * 0.01f; },
        .is_visible = []() { return brdf_diffuse == 2.f && IsAdvancedMode(); },
    },
    new renodx::utils::settings::Setting{
        .key = "PointLightSpecular",
        .binding = &shader_injection.custom_point_light_specular,
        .default_value = 100.f,
        .label = "Point Light Specular",
        .section = "Lighting",
        .tooltip = "Specular highlight intensity of local point, spot and area lights (100 = vanilla, 0 = off).\n"
                   "Reduces artificial glossy blobs on non-metallic world surfaces from room/fireplace lights\n"
                   "so real SSR reflections show through cleanly, while keeping diffuse lighting, shadows, sun\n"
                   "specular, characters/monsters, semi-transparent draws and metallic surfaces protected\n"
                   "(metal protection scales linearly with metallic; full at metallic = 1).\n"
                   "Requires renodx\\ffxiv-point-lights.pak alongside the add-on.",
        .max = 100.f,
        .parse = [](float value) { return value * 0.01f; },
    },
    new renodx::utils::settings::Setting{
        .key = "PointLightSpecularScope",
        .binding = &shader_injection.custom_point_light_specular_scope,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 0.f,
        .label = "Specular Scope",
        .section = "Lighting",
        .tooltip = "Which non-metallic world surfaces Point Light Specular affects (characters/monsters and\n"
                   "semi-transparent draws stay untouched; metal protection scales with metallic):\n"
                   "Floors: upward-facing world surfaces, including horizontal furniture tops (vertical walls,\n"
                   "pillars and furniture sides keep their shine).\n"
                   "Smooth World: world surfaces within the stored SSR Max Roughness cutoff (including wet\n"
                   "surfaces; still uses that stored cutoff when SSR is off).\n"
                   "World (Non-Metallic): all non-metallic world surfaces.",
        .labels = {"Floors", "Smooth World", "World (Non-Metallic)"},
        .is_enabled = []() { return shader_injection.custom_point_light_specular < 1.f; },
    },
    new renodx::utils::settings::Setting{
        .key = "SSSEnable",
        .binding = &shader_injection.custom_sss,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 0.f,
        .label = "Contact Shadows",
        .section = "Contact Shadows",
        .tooltip = "Screen space contact shadows: short shadows of small details the shadow maps miss\n"
                   "(feet, furniture, stones, folds of clothing).",
    },
    new renodx::utils::settings::Setting{
        .key = "SSSLength",
        .binding = &shader_injection.custom_sss_length,
        .default_value = 0.5f,
        .label = "Length",
        .section = "Contact Shadows",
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
        .label = "Thickness",
        .section = "Contact Shadows",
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
        .label = "Strength",
        .section = "Contact Shadows",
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
        .label = "Point Lights",
        .section = "Contact Shadows",
        .tooltip = "Also trace contact shadows for lamps, torches, spot and area lights (interiors, night).\n"
                   "Costs more where many lights overlap. Requires renodx\\ffxiv-point-lights.pak.",
        .is_enabled = []() { return shader_injection.custom_sss != 0.f; },
        .on_change_value = [](float, float) { ApplyDerivedSettings(); },
    },
    new renodx::utils::settings::Setting{
        .key = "SSSPointLightsMask",
        .binding = &sss_point_lights_mask,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 0.f,
        .label = "Shadow Mask (Debug)",
        .section = "Contact Shadows",
        .tooltip = "Shows the contact shadow mask of the point, spot and area lights instead of their light\n"
                   "(white = lit, dark = shadowed).",
        .is_enabled = []() { return shader_injection.custom_sss != 0.f && sss_point_lights != 0.f; },
        .on_change_value = [](float, float) { ApplyDerivedSettings(); },
        .is_visible = &IsAdvancedMode,
    },
    new renodx::utils::settings::Setting{
        .key = "LightShafts",
        .binding = &light_shafts::setting_strength,
        .default_value = 0.f,
        .label = "Light Shafts",
        .section = "Light Shafts",
        .tooltip = "Sun and moon light up the air and shine in shafts between trees and buildings, most when you look\n"
                   "towards them. 0 = off (vanilla), 100 = a good start. Needs the game's shadows.\n"
                   "Without anything that casts shadows it looks like a light haze.\n"
                   "Hair, glass and effects are drawn later and get no shafts.",
        .max = 200.f,
    },
    new renodx::utils::settings::Setting{
        .key = "LightShaftsDebug",
        .binding = &light_shafts_debug,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 0.f,
        .label = "Light Shafts Debug View",
        .section = "Light Shafts",
        .tooltip = "Shows only the light of the shafts, over black. Writes their reach, the light and the fog to\n"
                   "ReShade.log each time it is turned on.",
        .is_enabled = []() { return light_shafts::setting_strength > 0.f; },
        .on_change_value = [](float, float) { ApplyDerivedSettings(); },
        .is_visible = &IsAdvancedMode,
    },
    new renodx::utils::settings::Setting{
        .key = "ParallaxImproved",
        .binding = &shader_injection.custom_parallax,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 0.f,
        .label = "Improved Parallax",
        .section = "Parallax Mapping",
        .tooltip = "The raised stones and joints of floors and walls (the game's parallax occlusion mapping):\n"
                   "finer steps with a refined hit, so less smearing at flat angles, and the relief fades out\n"
                   "further away. Requires renodx\\ffxiv-parallax.pak.",
        .is_enabled = []() { return parallax::pack.Loaded(); },
    },
    new renodx::utils::settings::Setting{
        .key = "ParallaxDepth",
        .binding = &shader_injection.custom_parallax_depth,
        .default_value = 100.f,
        .label = "Depth",
        .section = "Parallax Mapping",
        .tooltip = "Depth of the relief with Improved Parallax (100 = vanilla).",
        .max = 200.f,
        .is_enabled = []() { return parallax::pack.Loaded() && shader_injection.custom_parallax != 0.f; },
        .parse = [](float value) { return value * 0.01f; },
    },
    new renodx::utils::settings::Setting{
        .key = "ParallaxShadows",
        .binding = &parallax::setting_shadows,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 0.f,
        .label = "Self Shadows",
        .section = "Parallax Mapping",
        .tooltip = "Sun (and moon) shadows of the raised parts onto the relief around them. Works with the game's\n"
                   "parallax and the improved one. Requires renodx\\ffxiv-parallax.pak.",
        .is_enabled = []() { return parallax::pack.Loaded(); },
    },
    new renodx::utils::settings::Setting{
        .key = "ParallaxShadowStrength",
        .binding = &parallax::setting_shadow_strength,
        .default_value = 100.f,
        .label = "Shadow Strength",
        .section = "Parallax Mapping",
        .max = 100.f,
        .is_enabled = []() { return parallax::pack.Loaded() && parallax::setting_shadows != 0.f; },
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
        .key = "GIThicknessMode",
        .binding = &gi::thickness_mode,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 0.f,
        .label = "Thickness Mode",
        .section = "Global Illumination",
        .tooltip = "How thick objects are assumed behind their visible front, which decides where they block\n"
                   "bounce light. Auto gives every object its own thickness from its extent on screen (thin\n"
                   "railings and leaves block less behind them, walls stay solid). Fixed uses 0.5 m for all.\n"
                   "Auto costs almost nothing extra (about 0.07 ms at 3440x1440).",
        .labels = {"Auto", "Fixed"},
        .is_enabled = []() { return shader_injection.custom_gi != 0.f; },
        .is_visible = &IsAdvancedMode,
    },
    new renodx::utils::settings::Setting{
        .key = "GIDebug",
        .binding = &gi_debug,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 0.f,
        .label = "Debug View",
        .section = "Global Illumination",
        .tooltip = "Shows only the bounce light on screen, 4x brightened (black = none). In the image it is\n"
                   "multiplied by the surface color, so it looks weaker there.",
        .is_enabled = []() { return shader_injection.custom_gi != 0.f; },
        .on_change_value = [](float, float) { ApplyDerivedSettings(); },
        .is_visible = &IsAdvancedMode,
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
        .key = "SSRFastRoughRays",
        .binding = &shader_injection.custom_ssr_fast_rough,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 0.f,
        .label = "Fast Rough Rays",
        .section = "Screen Space Reflections",
        .tooltip = "Faster reflections on rough surfaces: fewer search steps and a shorter range (80 instead\n"
                   "of 200 m) the rougher the surface, and one filtered fetch of the scene color. Distant\n"
                   "reflections on rough floors fade out earlier. Mirrors and wet surfaces are unchanged.",
        .is_enabled = []() { return shader_injection.custom_ssr != 0.f; },
    },
    new renodx::utils::settings::Setting{
        .key = "SSRDebug",
        .binding = &ssr_debug,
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
        .on_change_value = [](float, float) { ApplyDerivedSettings(); },
        .is_visible = &IsAdvancedMode,
    },
    new renodx::utils::settings::Setting{
        .key = "WaterReflections",
        .binding = &water_reflections::setting_enabled,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 0.f,
        .label = "Water Reflections",
        .section = "Water",
        .tooltip = "Improves the game's own water reflections (needs Real-time Reflections in the game's\n"
                   "settings): finds more and closer hits, so ships, rocks and buildings show in the water\n"
                   "instead of a faint smear. Independent of Screen Space Reflections. Off = vanilla.",
    },
    new renodx::utils::settings::Setting{
        .key = "WaterReflectionSharpness",
        .binding = &shader_injection.custom_water_reflection_sharpness,
        .default_value = 75.f,
        .label = "Water Sharpness",
        .section = "Water",
        .tooltip = "How sharp the water reflections are where a ray hit. 0 = vanilla, which shows mostly its\n"
                   "blurred copy.",
        .max = 100.f,
        .is_enabled = []() { return water_reflections::setting_enabled != 0.f; },
        .parse = [](float value) { return value * 0.01f; },
    },
    new renodx::utils::settings::Setting{
        .key = "WaterReflectionFullResolution",
        .binding = &water_full_resolution::setting_enabled,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 1.f,
        .label = "Water Full Resolution",
        .section = "Water",
        .tooltip = "Traces the water reflections for every pixel instead of every fourth: finer edges, waves and\n"
                   "stars, for more GPU time with much water in the picture. Off = vanilla.",
        .is_enabled = []() { return water_reflections::setting_enabled != 0.f; },
    },
    new renodx::utils::settings::Setting{
        .key = "WaterReflectionWaves",
        .binding = &shader_injection.custom_water_waves,
        .default_value = 50.f,
        .label = "Water Waves",
        .section = "Water",
        .tooltip = "How much the waves bend the water reflections: they break up and stretch towards you on moving\n"
                   "water and stay clear on calm water. 0 = vanilla, which reflects as if the water was flat.\n"
                   "What a ray doesn't find on screen: see Water Sky.",
        .max = 100.f,
        .is_enabled = []() { return water_reflections::setting_enabled != 0.f; },
        .parse = [](float value) { return value * 0.01f; },
    },
    new renodx::utils::settings::Setting{
        .key = "WaterReflectionSky",
        .binding = &shader_injection.custom_water_sky,
        .default_value = 100.f,
        .label = "Water Sky",
        .section = "Water",
        .tooltip = "Reflects the real sky with its clouds and stars in the water, with the full waves. 0 = vanilla,\n"
                   "which shows a blurred environment map. Under roofs and in caves that one stays. Moon and sun are not\n"
                   "in the reflected sky.",
        .max = 100.f,
        .is_enabled = []() { return water_reflections::setting_enabled != 0.f; },
        .parse = [](float value) { return value * 0.01f; },
    },
    new renodx::utils::settings::Setting{
        .key = "WaterReflectionRipples",
        .binding = &water_reflections::setting_ripples,
        .default_value = 50.f,
        .label = "Water Rain Ripples",
        .section = "Water",
        .tooltip = "Strength of the rings rain drops leave on lakes, rivers and the sea near the camera, only while it\n"
                   "rains. Needs Water Sky, sharpest with Water Full Resolution. 0 = vanilla, no rings.",
        .max = 100.f,
        .is_enabled = []() {
          return water_reflections::setting_enabled != 0.f && shader_injection.custom_water_sky != 0.f;
        },
        .parse = [](float value) { return value * 0.01f; },
    },
    new renodx::utils::settings::Setting{
        .key = "RainPuddles",
        .binding = &puddles::setting_enabled,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 0.f,
        .label = "Rain Puddles",
        .section = "Rain Puddles",
        .tooltip = "Puddles on level ground while the game's world is wet (rain). They reflect what is on screen\n"
                   "with Screen Space Reflections on, else only the game's environment map. After a loading screen\n"
                   "they start at zero and grow within about a minute.",
        .on_change_value = [](float, float) { ApplyDerivedSettings(); },
    },
    new renodx::utils::settings::Setting{
        .key = "RainPuddleAmount",
        .binding = &puddles::setting_amount,
        .default_value = 40.f,
        .label = "Amount",
        .section = "Rain Puddles",
        .tooltip = "How much of the level ground is under water when it is fully wet, in percent.",
        .max = 100.f,
        .is_enabled = &puddles::PuddlesEnabled,
        .parse = [](float value) { return value * 0.01f; },
    },
    new renodx::utils::settings::Setting{
        .key = "RainPuddleSize",
        .binding = &shader_injection.custom_puddle_size,
        .default_value = 3.f,
        .label = "Size",
        .section = "Rain Puddles",
        .tooltip = "Size of the puddles in world units (yalms).",
        .min = 1.f,
        .max = 10.f,
        .format = "%.1f",
        .is_enabled = &puddles::PuddlesEnabled,
    },
    new renodx::utils::settings::Setting{
        .key = "RainRipples",
        .binding = &puddles::setting_ripples,
        .default_value = 50.f,
        .label = "Rain Ripples",
        .section = "Rain Puddles",
        .tooltip = "Strength of the rings rain drops leave in the puddles, only while it rains. They replace the\n"
                   "game's splashes there. 0 = still water with the game's splashes.",
        .max = 100.f,
        .is_enabled = &puddles::PuddlesEnabled,
        .parse = [](float value) { return value * 0.01f; },
    },
    new renodx::utils::settings::Setting{
        .key = "RainDryUnderCover",
        .binding = &shader_injection.custom_puddle_dry,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 1.f,
        .label = "Dry Under Cover",
        .section = "Rain Puddles",
        .tooltip = "Keeps the ground under roofs, bridges and trees dry, and rain, splashes and snow out (the game\n"
                   "only knows roughly where the sky is visible). Uses the height map of Sky Occlusion, so that\n"
                   "has to be on.",
        .is_enabled = []() { return puddles::Enabled() && sky_occlusion::Enabled(); },
    },
    new renodx::utils::settings::Setting{
        .key = "RainPuddleDebug",
        .binding = &puddle_debug,
        .value_type = renodx::utils::settings::SettingValueType::INTEGER,
        .default_value = 0.f,
        .label = "Debug View",
        .section = "Rain Puddles",
        .tooltip = "Wetness: the game's wetness (black none, blue up to 0.2, green 0.5, yellow 0.8, red above).\n"
                   "Puddles: where the puddles are (white).\n"
                   "Under Cover: ground kept dry by a roof above it (white), only shown where it would be wet.\n"
                   "Snow (while it snows, with Snow Cover on): white where it can lie, green on grass. Not where it\n"
                   "is red (glows), yellow (steep), magenta (underside), blue (under a roof), cyan (below water).",
        .labels = {"Off", "Wetness", "Puddles", "Under Cover", "Snow"},
        .is_enabled = &puddles::Enabled,
        .on_change_value = [](float, float) { ApplyDerivedSettings(); },
        .is_visible = &IsAdvancedMode,
    },
    new renodx::utils::settings::Setting{
        .key = "RainLight",
        .binding = &rain_light::setting_strength,
        .default_value = 0.f,
        .label = "Lit by Lamps",
        .section = "Rain and Snowfall",
        .tooltip = "Lamps light falling rain, its splashes and snow flakes, most of all with the lamp behind them (in\n"
                   "vanilla they have the same color everywhere). Without shadows. In percent, 0 = vanilla.",
        .max = 200.f,
        .parse = [](float value) { return value * 0.01f; },
    },
    new renodx::utils::settings::Setting{
        .key = "SnowCover",
        .binding = &puddles::setting_snow,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 0.f,
        .label = "Snow Cover",
        .section = "Snow Cover (Experimental)",
        .tooltip = "Snow stays on everything that faces the sky while the game lets it snow (vanilla only draws\n"
                   "flakes). It gets deeper over about 90 seconds and melts as slowly afterwards; after a\n"
                   "loading screen it starts over. Sky Occlusion keeps it out from under roofs, bridges and trees;\n"
                   "without it, only the game's rough idea of where the sky is visible does.",
        .on_change_value = [](float, float) { ApplyDerivedSettings(); },
    },
    new renodx::utils::settings::Setting{
        .key = "SnowAmount",
        .binding = &puddles::setting_snow_amount,
        .default_value = 80.f,
        .label = "Snow Amount",
        .section = "Snow Cover (Experimental)",
        .tooltip = "How deep the snow gets, in percent. Below 70 the ground still shows through, at 100 it hides most\n"
                   "of the structure below.",
        .max = 100.f,
        .is_enabled = &puddles::SnowEnabled,
        .parse = [](float value) { return value * 0.01f; },
    },
    new renodx::utils::settings::Setting{
        .key = "WeatherFollowRelief",
        .binding = &parallax::setting_follow_relief,
        .default_value = 70.f,
        .label = "Follow Relief",
        .section = "Puddles and Snow",
        .tooltip = "Puddles: water gathers in the joints between the stones first and leaves their tops for last\n"
                   "(only on floors with the game's parallax mapping). Snow: how much of the structure below shows\n"
                   "on a closed cover, less the deeper it is (0 = only faintly). Requires renodx\\ffxiv-parallax.pak.",
        .max = 100.f,
        .is_enabled = []() { return parallax::pack.Loaded() && puddles::Enabled(); },
        .parse = [](float value) { return value * 0.01f; },
    },
    new renodx::utils::settings::Setting{
        .key = "ReactivePupils",
        .binding = &pupils::setting_enabled,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 0.f,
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
          ImGui::Text("Eye adaptation: exposure %.4f (vanilla %.4f), pupil scale %.2f", pupils::state.exposure,
                      pupils::state.vanilla_exposure, shader_injection.custom_pupil_scale);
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
        .tooltip = "Sets this preset back to the defaults: HDR tone mapping, every other effect off or vanilla.",
        .on_change = []() {
          renodx::utils::settings::ResetSettings();
          ApplyDerivedSettings();  // ResetSettings writes the values without the change callbacks
        },
    },
    new renodx::utils::settings::Setting{
        .value_type = renodx::utils::settings::SettingValueType::CUSTOM,
        .label = "Author's Choice",
        .section = "Options",
        .group = "button-line-1",
        .tooltip = "Sets this preset to the look the mod's author plays with: nearly everything on, so it costs much more\n"
                   "GPU time. Adjust the quality settings to your GPU afterwards.\n"
                   "Your brightness, output, letterbox and the options on this page stay as they are.",
        .on_draw = []() {
          static int preset = 0;  // the one the question is about
          bool applied = false;
          if (ImGui::Button("Author's Choice")) {
            preset = renodx::utils::settings::preset_index;
            ImGui::OpenPopup("confirm");
          }
          if (ImGui::BeginPopup("confirm")) {
            ImGui::Text("Replace the settings of Preset %d?", preset);
            applied = ImGui::Button("Apply");
            ImGui::SameLine();
            const bool cancelled = ImGui::Button("Cancel");
            // A hotkey may have switched the preset behind the popup.
            const bool switched = preset != renodx::utils::settings::preset_index;
            applied = applied && !switched;
            if (applied) {
              ApplyAuthorsChoice();
            }
            if (applied || cancelled || switched) {
              ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
          }
          return applied;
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
        .label = "RenoDX by ShortFuse. FFXIV mod by Ersh with a lot of help from Pumbo. Bloom controls based on work by jann-hann. GT-VBAO after Therrien et al. and Mirko Salm. Multi-bounce AO after Jimenez et al. (2016). Global illumination after Therrien et al. (visibility bitmask), own implementation. CORTAO by Daniel Isheden (MIT). EON BRDF by Portsmouth, Kutz, Hill. Hammon BRDF after Earl Hammon Jr. Contact shadows inspired by Bend Studio (Days Gone), own implementation. Motion blur after McGuire et al. (2012), inspired by ReBlur (4lex4nder), own implementation. Bloom pyramid and bokeh depth of field after Jimenez (Call of Duty: Advanced Warfare, SIGGRAPH 2014). Proxima BRDF after Jimenez et al. (Callisto Protocol), port by ElSuicio (MIT). PsychoV and RenoDRT by ShortFuse. Prism tone mapper by Jon (MIT). Menu search and Info page after Rat's Endfield mod (MIT).",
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
      {"RemoveCutsceneLetterbox", 0.f},
      {"RenderReShadeBeforeUI", 0.f},
      {"DepthOfField", 0.f},
      {"DepthOfFieldFullResolution", 0.f},
      {"MotionBlur", 0.f},
      {"AOMode", 0.f},
      {"BRDFDiffuse", 0.f},
      {"BRDFLightsOff", 0.f},
      {"PointLightSpecular", 100.f},
      {"SSSEnable", 0.f},
      {"SSSPointLightsMask", 0.f},
      {"LightShafts", 0.f},
      {"LightShaftsDebug", 0.f},
      {"ParallaxImproved", 0.f},
      {"ParallaxShadows", 0.f},
      {"GIEnable", 0.f},
      {"GIDebug", 0.f},
      {"SSREnable", 0.f},
      {"SSRDebug", 0.f},
      {"WaterReflections", 0.f},
      {"RainPuddles", 0.f},
      {"RainPuddleDebug", 0.f},
      {"RainLight", 0.f},
      {"SnowCover", 0.f},
      {"AOResolution", 0.f},
      {"AOResolutionVanilla", 0.f},
      {"AOMultiBounce", 0.f},
      {"AOBentNormals", 0.f},
      {"AOSpecularOcclusion", 0.f},
      {"AODebug", 0.f},
      {"AOSkyOcclusionOn", 0.f},
      {"AOSkyOcclusionOnGTVBAO", 0.f},
      {"AOSkyOcclusionOnVanilla", 0.f},
  });
}

}  // namespace user_settings
