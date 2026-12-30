/*
 * Prism Primaries Custom 1 and 2: the text of the Copy HLSL button of Jon's Prism Primary Tool,
 * pasted in the menu, one slot each (A/B in game). Its three matrices are the primaries; its
 * grading (the comment lines under them: grading, contrast function, compression, white clip) goes
 * to Prism's sliders only on request (button, ReadGrading; the active preset's values, saved like a
 * slider change). Global, not per preset; each slot is saved as its 27 numbers
 * (the ReShade ini keeps one line per value, commas split values), and the text field shows them
 * again in the tool's format after a restart. The active slot's matrices go to the shader data
 * every frame (Apply, from ApplyDerivedSettings); without a valid paste Prism runs BT.2020.
 */

#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cfloat>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <include/reshade.hpp>

#include "../../../utils/platform.hpp"
#include "../../../utils/settings.hpp"
#include "../core/scene_capture.hpp"
#include "../core/shader_injection.hpp"
#include "../shared.h"

namespace prism_custom {

inline constexpr float kFirstSlot = 3.f;  // Prism Primaries: 3 = Custom 1, 4 = Custom 2
inline constexpr const char* kToolUrl = "https://oopydoopy.github.io/Prism-Primary-Tool/";
// Prism 1.1.1 Copy HLSL exports the 3-matrix attenuation triplet as #define macros; older v1.0
// pastes only carry static const float3x3 PRISM_INSET = { ... } (loaded as all three).
inline constexpr std::array<const char*, 3> kNames = {
    "PRISM_DEFAULT_INSET_LOW",
    "PRISM_DEFAULT_INSET_MID",
    "PRISM_DEFAULT_INSET_HIGH",
};
inline constexpr std::array<std::array<const char*, 3>, 2> kKeys = {{
    {"PrismCustomInsetLow", "PrismCustomInsetMid", "PrismCustomInsetHigh"},
    {"PrismCustom2InsetLow", "PrismCustom2InsetMid", "PrismCustom2InsetHigh"},
}};
inline constexpr std::array<const char*, 2> kLegacyInsetKeys = {"PrismCustomInset", "PrismCustom2Inset"};

struct Slot {
  std::array<char, 8192> text = {};
  std::array<float, 27> values = {};  // inset low, mid, high, row by row
  bool valid = false;                 // values hold a valid paste
  bool ok = false;                    // the text field matches them (green status)
  bool singular_at_attenuation = false;  // interpolated inset at active Attenuation is singular (MID fallback)
  std::string status = "Paste the text of Copy HLSL here.";
  std::vector<std::pair<std::string, float>> grading;  // the tool's grading in the text (ReadGrading)
};
inline std::array<Slot, 2> slots;
inline float active_attenuation = 0.5f;

inline Slot* ActiveSlot() {
  const int64_t index = std::lround(shader_injection.custom_prism_primaries - kFirstSlot);
  return (index >= 0 && index < static_cast<int64_t>(slots.size()) ? &slots[static_cast<size_t>(index)] : nullptr);
}

// A paste must give invertible, finite matrices (zeros or huge numbers would break Prism).
inline bool IsInvertible(const float* m) {
  const float determinant = m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6])
                            + m[2] * (m[3] * m[7] - m[4] * m[6]);
  return std::isfinite(determinant) && std::abs(determinant) >= 1e-4f;
}

// The active slot's matrices into the shader data (every frame, so preset loads and the dropdown
// need nothing else). Checks the interpolated matrix at the current Attenuation against the same
// piecewise formula as prism.hlsl and falls back to MID if the interpolation crosses a singularity.
inline void Apply(float attenuation) {
  active_attenuation = attenuation;
  Slot* slot = ActiveSlot();
  const bool valid = slot != nullptr && slot->valid;
  shader_injection.custom_prism_custom_valid = (valid ? 1.f : 0.f);
  if (!valid) {
    if (slot != nullptr) {
      slot->singular_at_attenuation = false;
    }
    return;
  }
  static_assert(offsetof(ShaderInjectData, custom_prism_inset_high_8)
                        - offsetof(ShaderInjectData, custom_prism_inset_low_0)
                    == 26 * sizeof(float),
                "the 27 custom Prism floats must be contiguous (copied at once)");
  const float b = (std::isfinite(attenuation) ? std::clamp(attenuation, 0.f, 1.f) : 0.5f);
  const bool lower = b <= 0.5f;
  const float* from = (lower ? &slot->values[0] : &slot->values[9]);
  const float* to = (lower ? &slot->values[9] : &slot->values[18]);
  const float t = (lower ? b * 2.f : (b - 0.5f) * 2.f);
  const float weight = (lower ? t * t : t);
  std::array<float, 9> resolved = {};
  for (size_t i = 0; i < resolved.size(); ++i) {
    resolved[i] = from[i] + (to[i] - from[i]) * weight;
  }
  slot->singular_at_attenuation = !IsInvertible(resolved.data());
  if (slot->singular_at_attenuation) {
    const size_t matrix_bytes = 9u * sizeof(float);
    std::memcpy(&shader_injection.custom_prism_inset_low_0, &slot->values[9], matrix_bytes);
    std::memcpy(&shader_injection.custom_prism_inset_mid_0, &slot->values[9], matrix_bytes);
    std::memcpy(&shader_injection.custom_prism_inset_high_0, &slot->values[9], matrix_bytes);
  } else {
    std::memcpy(&shader_injection.custom_prism_inset_low_0, slot->values.data(), slot->values.size() * sizeof(float));
  }
}

inline bool IsPrismSeparator(char c) {
  return c == ',' || c == '\\' || std::isspace(static_cast<unsigned char>(c)) != 0;
}

// Reads 9 numbers between text and end (separated by commas or spaces, an "f" suffix allowed);
// returns the position after them, nullptr if there are fewer or one isn't finite (nan, inf,
// overflow). from_chars/to_chars: bounded and independent of the C locale.
inline const char* ParsePrismNumbers(const char* text, const char* end, float* out) {
  for (int i = 0; i < 9; ++i) {
    const char* const before_sep = text;
    while (text < end && IsPrismSeparator(*text)) ++text;
    if (i > 0 && text == before_sep) return nullptr;
    if (text < end && *text == '+') {
      ++text;
      if (text < end && (*text == '+' || *text == '-')) return nullptr;
    }
    const auto [next, error] = std::from_chars(text, end, out[i]);
    if (error != std::errc{} || !std::isfinite(out[i])) return nullptr;
    text = next;
    if (text < end && (*text == 'f' || *text == 'F')) {
      ++text;
    }
  }
  return text;
}

inline void AppendPrismNumber(std::string* text, float value) {
  std::array<char, 32> number = {};
  const auto result = std::to_chars(number.data(), number.data() + number.size(), value, std::chars_format::general, 9);
  text->append(number.data(), result.ptr);
}

// Part of a name or number: a name found in the text must not continue one (PRISM_INSET also
// starts PRISM_INSET_TO_XYZ, saturation ends highlight_saturation), a value must end there.
inline bool IsNameChar(char c) {
  return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
}

// Parses either "<name> = { ... }" (v1.0 static const) or "<name> float3x3( ... )" (v1.1 #define
// macro with '\' continuations), not inside a "//" comment. The name must stand alone.
inline bool ParsePrismMatrix(std::string_view text, std::string_view name, float* out) {
  const char* const text_end = text.data() + text.size();
  auto skip_space = [&text](size_t pos) {
    while (pos < text.size() && (text[pos] == '\\' || std::isspace(static_cast<unsigned char>(text[pos])) != 0)) {
      ++pos;
    }
    return pos;
  };
  for (size_t pos = text.find(name); pos != std::string_view::npos; pos = text.find(name, pos + 1)) {
    if (pos > 0 && IsNameChar(text[pos - 1])) continue;
    if (pos + name.size() < text.size() && IsNameChar(text[pos + name.size()])) continue;
    const size_t line_start = text.rfind('\n', pos);
    const size_t from = (line_start == std::string_view::npos ? 0u : line_start);
    if (text.substr(from, pos - from).find("//") != std::string_view::npos) continue;
    size_t next = skip_space(pos + name.size());
    char close = '\0';
    if (next < text.size() && text[next] == '=') {
      next = skip_space(next + 1u);
      if (next >= text.size() || text[next] != '{') continue;
      close = '}';
    } else if (text.substr(next).starts_with("float3x3")) {
      next = skip_space(next + 8u);
      if (next >= text.size() || text[next] != '(') continue;
      close = ')';
    } else {
      continue;
    }
    const char* end = ParsePrismNumbers(text.data() + next + 1u, text_end, out);
    if (end == nullptr) continue;
    while (end < text_end && IsPrismSeparator(*end)) ++end;
    if (end < text_end && *end == close) return true;
  }
  return false;
}

// The tool's grading names in Copy HLSL's comment lines and Prism's setting keys (sliders in the
// tool's units; Deep Shadow is the tool's slider, the text has its fifth power). Peak is not taken:
// it comes from the display settings. "contrast function" is read as a word (pow / anchored).
inline constexpr std::array<std::pair<const char*, const char*>, 13> kGrading = {{
    {"saturation", "PrismSaturation"},
    {"highlight_saturation", "PrismHighlightSaturation"},
    {"attenuation", "PrismAttenuation"},
    {"anchor_in", "PrismAnchorIn"},
    {"anchor_out", "PrismAnchorOut"},
    {"contrast", "PrismContrast"},
    {"deep_shadow", "PrismDeepShadow"},
    {"highlight_definition", "PrismHighlightDefinition"},
    {"shadow_softness", "PrismShadowSoftness"},
    {"highlight_intensity", "PrismHighlightIntensity"},
    {"shadow_brightness", "PrismShadowBrightness"},
    {"compression", "PrismCompression"},
    {"white clip", "PrismWhiteClip"},
}};

// "name=value" in a "//" line of the text, the name standing alone; spaces around '=' are fine.
// Returns the position of the value, npos if not found.
inline size_t FindGradingValue(std::string_view text, std::string_view name) {
  auto skip_blank = [&text](size_t pos) {
    while (pos < text.size() && (text[pos] == ' ' || text[pos] == '\t')) ++pos;
    return pos;
  };
  for (size_t pos = text.find(name); pos != std::string_view::npos; pos = text.find(name, pos + 1)) {
    if (pos > 0 && IsNameChar(text[pos - 1])) continue;
    const size_t equals = skip_blank(pos + name.size());
    if (equals >= text.size() || text[equals] != '=') continue;
    const size_t line_start = text.rfind('\n', pos);
    const size_t from = (line_start == std::string_view::npos ? 0u : line_start);
    if (text.substr(from, pos - from).find("//") == std::string_view::npos) continue;
    return skip_blank(equals + 1u);
  }
  return std::string_view::npos;
}

// The tool's grading in a pasted text as Prism's setting values (empty if it has none); a value
// must end where the number or word does ("1.2abc" and "powered" are not taken). Clamped to the
// sliders' ranges when applied (Draw).
inline std::vector<std::pair<std::string, float>> ReadGrading(std::string_view text) {
  const char* const text_end = text.data() + text.size();
  std::vector<std::pair<std::string, float>> values;
  for (const auto& [name, key] : kGrading) {
    const size_t pos = FindGradingValue(text, name);
    if (pos == std::string_view::npos) continue;
    float value = 0.f;
    const char* number = text.data() + pos;
    if (number < text_end && *number == '+') {
      ++number;  // from_chars takes no '+'
      if (number < text_end && (*number == '+' || *number == '-')) continue;
    }
    const auto [next, error] = std::from_chars(number, text_end, value);
    if (error != std::errc{} || !std::isfinite(value) || (next < text_end && (IsNameChar(*next) || *next == '.'))) continue;
    if (std::string_view(key) == "PrismDeepShadow") {
      value = std::pow(std::max(value, 0.f), 0.2f);
    }
    values.emplace_back(key, value);
  }
  if (const size_t pos = FindGradingValue(text, "contrast function"); pos != std::string_view::npos) {
    std::string word;
    for (size_t at = pos; at < text.size() && IsNameChar(text[at]); ++at) {
      word += static_cast<char>(std::tolower(static_cast<unsigned char>(text[at])));
    }
    if (word == "pow" || word == "anchored") {
      values.emplace_back("PrismContrastFunction", (word == "pow" ? 1.f : 0.f));
    }
  }
  return values;
}

// After an edit of a slot's text field: on success its matrices are saved and go live, otherwise
// the last valid ones stay. Each matrix must be invertible (a paste of zeros would turn Prism off).
inline void ReadText(size_t index) {
  Slot& slot = slots[index];
  const std::string_view text(slot.text.data());
  slot.grading.clear();
  slot.ok = false;
  const std::string keep = (slot.valid ? ", the last valid primaries stay." : ".");
  if (text.find_first_not_of(" \t\r\n") == std::string_view::npos) {
    slot.status = "Field empty: paste the text of Copy HLSL here" + keep;
    return;
  }
  // Strip /* ... */ block comments for matrix and grading parsing (preserving line breaks and
  // // lines) so commented-out blocks cannot supply grading values or mix with active definitions,
  // and inline comments don't break number lists.
  std::string uncommented(text);
  bool in_block_comment = false;
  bool in_line_comment = false;
  for (size_t i = 0; i < uncommented.size(); ++i) {
    if (in_block_comment) {
      if (uncommented[i] == '*' && i + 1u < uncommented.size() && uncommented[i + 1u] == '/') {
        uncommented[i] = ' ';
        uncommented[i + 1u] = ' ';
        ++i;
        in_block_comment = false;
      } else if (uncommented[i] != '\n' && uncommented[i] != '\r') {
        uncommented[i] = ' ';
      }
    } else if (in_line_comment) {
      if (uncommented[i] == '\n') {
        in_line_comment = false;
      }
    } else if (uncommented[i] == '/' && i + 1u < uncommented.size()) {
      if (uncommented[i + 1u] == '*') {
        uncommented[i] = ' ';
        uncommented[i + 1u] = ' ';
        ++i;
        in_block_comment = true;
      } else if (uncommented[i + 1u] == '/') {
        in_line_comment = true;
        ++i;
      }
    }
  }
  slot.grading = ReadGrading(uncommented);
  bool any_modern_name = false;
  for (const char* name_cstr : kNames) {
    const std::string_view name(name_cstr);
    for (size_t pos = uncommented.find(name); pos != std::string::npos; pos = uncommented.find(name, pos + 1u)) {
      if (pos > 0u && IsNameChar(uncommented[pos - 1u])) continue;
      if (pos + name.size() < uncommented.size() && IsNameChar(uncommented[pos + name.size()])) continue;
      const size_t line_start = uncommented.rfind('\n', pos);
      const size_t from = (line_start == std::string::npos ? 0u : line_start);
      if (uncommented.substr(from, pos - from).find("//") != std::string::npos) continue;
      any_modern_name = true;
      break;
    }
    if (any_modern_name) break;
  }
  std::array<float, 27> values = {};
  bool parsed_triplet = true;
  const char* missing_name = nullptr;
  for (size_t i = 0; i < kNames.size(); ++i) {
    if (!ParsePrismMatrix(uncommented, kNames[i], &values[i * 9])) {
      parsed_triplet = false;
      missing_name = kNames[i];
      break;
    }
  }
  if (!parsed_triplet) {
    if (any_modern_name) {
      slot.status = std::string(missing_name) + " not found or incomplete" + keep;
      return;
    }
    // Fallback for Prism 1.0 pastes (only when no v1.1 macro name is present).
    if (!ParsePrismMatrix(uncommented, "PRISM_INSET", &values[0])) {
      slot.status = "PRISM_DEFAULT_INSET_LOW/MID/HIGH (or PRISM_INSET) not found or incomplete" + keep;
      return;
    }
    std::copy_n(values.data(), 9u, &values[9]);
    std::copy_n(values.data(), 9u, &values[18]);
  }
  for (size_t i = 0; i < kNames.size(); ++i) {
    if (!IsInvertible(&values[i * 9])) {
      slot.status = std::string(parsed_triplet ? kNames[i] : "PRISM_INSET") + " can't be inverted (broken paste?)" + keep;
      return;
    }
  }
  slot.values = values;
  slot.valid = true;
  slot.ok = true;
  slot.singular_at_attenuation = false;
  slot.status = (parsed_triplet ? "Custom primaries active (3-matrix attenuation)."
                                : "Custom primaries active (single inset, fixed attenuation).");
  for (size_t i = 0; i < kNames.size(); ++i) {
    std::string numbers;
    for (int j = 0; j < 9; ++j) {
      if (j > 0) {
        numbers += ' ';
      }
      AppendPrismNumber(&numbers, values[i * 9 + j]);
    }
    reshade::set_config_value(nullptr, renodx::utils::settings::global_name.c_str(), kKeys[index][i], numbers.c_str());
  }
  Apply(active_attenuation);
}

// At start: each slot's saved numbers, shown in its text field in the tool's format.
inline void Load() {
  for (size_t index = 0; index < slots.size(); ++index) {
    Slot& slot = slots[index];
    std::array<float, 27> values = {};
    bool any_modern_key = false;
    bool all_modern_valid = true;
    for (size_t i = 0; i < kNames.size(); ++i) {
      std::array<char, 512> numbers = {};
      size_t size = numbers.size() - 1u;  // the last char stays the terminator
      if (!reshade::get_config_value(nullptr, renodx::utils::settings::global_name.c_str(), kKeys[index][i],
                                     numbers.data(), &size)) {
        all_modern_valid = false;
      } else {
        any_modern_key = true;
        if (ParsePrismNumbers(numbers.data(), numbers.data() + std::strlen(numbers.data()), &values[i * 9]) == nullptr
            || !IsInvertible(&values[i * 9])) {
          all_modern_valid = false;
        }
      }
    }
    bool loaded = all_modern_valid;
    bool loaded_legacy = false;
    if (any_modern_key && !all_modern_valid) {
      slot.status = "Saved custom primaries incomplete or unreadable, paste them again.";
    } else if (!any_modern_key) {
      // Seamless migration from Prism 1.0 saved custom slots (only when no modern key exists).
      std::array<char, 512> legacy = {};
      size_t size = legacy.size() - 1u;
      if (reshade::get_config_value(nullptr, renodx::utils::settings::global_name.c_str(), kLegacyInsetKeys[index],
                                    legacy.data(), &size)) {
        if (ParsePrismNumbers(legacy.data(), legacy.data() + std::strlen(legacy.data()), &values[0]) != nullptr
            && IsInvertible(&values[0])) {
          std::copy_n(values.data(), 9u, &values[9]);
          std::copy_n(values.data(), 9u, &values[18]);
          loaded = true;
          loaded_legacy = true;
        } else {
          slot.status = "Saved legacy custom primaries unreadable, paste them again.";
        }
      }
    }
    if (!loaded) continue;
    std::string text;
    for (size_t i = 0; i < kNames.size(); ++i) {
      text += "#define " + std::string(kNames[i]) + " float3x3( \\\n";
      for (int j = 0; j < 9; ++j) {
        text += (j % 3 == 0 ? "  " : ", ");
        AppendPrismNumber(&text, values[i * 9 + j]);
        text += 'f';
        if (j % 3 == 2) {
          text += (j < 8 ? ", \\\n" : ")\n");
        }
      }
    }
    slot.text[text.copy(slot.text.data(), slot.text.size() - 1u)] = '\0';
    slot.values = values;
    slot.valid = true;
    slot.ok = true;
    const bool identical_triplet = std::equal(values.begin(), values.begin() + 9, values.begin() + 9)
                                   && std::equal(values.begin(), values.begin() + 9, values.begin() + 18);
    slot.status = (loaded_legacy || identical_triplet
                       ? "Custom primaries active (single inset, fixed attenuation)."
                       : "Custom primaries active (3-matrix attenuation).");
  }
  Apply(active_attenuation);
}

// Menu: scene capture for the tool, link to the tool, the active slot's text field, status and, while
// the text is a valid paste with the tool's grading, the button that applies it (clamped to the
// sliders' ranges). Returns true when it did (the menu then saves the preset).
inline bool Draw() {
  Slot* slot = ActiveSlot();
  if (slot == nullptr) return false;
  if (ImGui::Button("Save Scene EXR")) {
    scene_capture::Request();
  }
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip("Saves the image the tone mappers get as an OpenEXR file in the game folder (scene linear\n"
                      "BT.709, game white = 1, no UI, before exposure, Hue Shift and LUTs), to load it in the\n"
                      "Prism Tool. The next frame shows the raw image once.");
  }
  ImGui::SameLine();
  if (ImGui::Button("Open Prism Tool")) {
    renodx::utils::platform::LaunchURL(kToolUrl);
  }
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip("%s", kToolUrl);
  }
  ImGui::PushTextWrapPos(0.f);
  ImGui::TextDisabled("Set it up in the tool, press Copy HLSL and paste the text below.");
  ImGui::PopTextWrapPos();
  const size_t index = static_cast<size_t>(slot - slots.data());
  if (ImGui::InputTextMultiline((index == 0u ? "##PrismCustomHlsl1" : "##PrismCustomHlsl2"), slot->text.data(),
                                slot->text.size(), ImVec2(-FLT_MIN, ImGui::GetTextLineHeightWithSpacing() * 10.f))) {
    ReadText(index);
  }
  ImGui::TextColored((slot->ok ? ImVec4(0.5f, 0.9f, 0.5f, 1.f) : ImVec4(1.f, 0.6f, 0.4f, 1.f)), "%s",
                     slot->status.c_str());
  if (slot->singular_at_attenuation) {
    ImGui::TextColored(ImVec4(1.f, 0.6f, 0.4f, 1.f),
                       "Interpolated matrix is singular at current Attenuation: using MID fallback.");
  }
  if (!slot->valid) {
    ImGui::TextDisabled("Until then Prism runs with the BT.2020 primaries.");
  }
  if (!slot->ok || slot->grading.empty()) return false;  // grading only with the primaries it was made for
  const bool apply = ImGui::Button("Apply the tool's grading");
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip("Sets Prism's grading sliders of this preset to the values in the pasted text\n"
                      "(saturation, contrast, anchors, compression, white clip...). Not the peak: that comes\n"
                      "from your display settings. Only a fresh paste has these lines.");
  }
  if (!apply) return false;
  auto grading = slot->grading;
  for (auto& [key, value] : grading) {
    if (const auto* setting = renodx::utils::settings::FindSetting(key); setting != nullptr) {
      value = std::clamp(value, setting->min, setting->GetMax());
    }
  }
  renodx::utils::settings::UpdateSettings(grading);
  slot->status = "Custom primaries active, the tool's grading applied (" + std::to_string(grading.size()) + " values).";
  return true;
}

}  // namespace prism_custom
