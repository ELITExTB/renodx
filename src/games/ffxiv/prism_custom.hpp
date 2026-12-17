/*
 * Prism Primaries Custom 1 and 2: the text of the Copy HLSL button of Jon's Prism Primary Tool,
 * pasted in the menu, one slot each (A/B in game). Only its three matrices are used (the grading
 * lines are the mod's own sliders). Global, not per preset; each slot is saved as its 27 numbers
 * (the ReShade ini keeps one line per value, commas split values), and the text field shows them
 * again in the tool's format after a restart. The active slot's matrices go to the shader data
 * every frame (Apply, from ApplyDerivedSettings); without a valid paste Prism runs BT.2020.
 */

#pragma once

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

#include <include/reshade.hpp>

#include "../../utils/platform.hpp"
#include "../../utils/settings.hpp"
#include "./shader_injection.hpp"
#include "./shared.h"

namespace prism_custom {

inline constexpr float kFirstSlot = 3.f;  // Prism Primaries: 3 = Custom 1, 4 = Custom 2
inline constexpr const char* kToolUrl = "https://oopydoopy.github.io/Prism-Primary-Tool/";
inline constexpr std::array<const char*, 3> kNames = {"PRISM_INSET", "PRISM_INSET_TO_XYZ", "PRISM_OUTSET"};
// Custom 1 keeps the keys from when there was one slot.
inline constexpr std::array<std::array<const char*, 3>, 2> kKeys = {{
    {"PrismCustomInset", "PrismCustomInsetToXyz", "PrismCustomOutset"},
    {"PrismCustom2Inset", "PrismCustom2InsetToXyz", "PrismCustom2Outset"},
}};

struct Slot {
  std::array<char, 8192> text = {};
  std::array<float, 27> values = {};  // inset, inset to XYZ, outset, row by row
  bool valid = false;                 // values hold a valid paste
  bool ok = false;                    // the text field matches them (green status)
  std::string status = "Paste the text of Copy HLSL here.";
};
inline std::array<Slot, 2> slots;

inline Slot* ActiveSlot() {
  const int64_t index = std::lround(shader_injection.custom_prism_primaries - kFirstSlot);
  return (index >= 0 && index < static_cast<int64_t>(slots.size())) ? &slots[static_cast<size_t>(index)] : nullptr;
}

// The active slot's matrices into the shader data (every frame, so preset loads and the dropdown
// need nothing else).
inline void Apply() {
  const Slot* slot = ActiveSlot();
  const bool valid = slot != nullptr && slot->valid;
  shader_injection.custom_prism_custom_valid = valid ? 1.f : 0.f;
  if (!valid) return;
  static_assert(offsetof(ShaderInjectData, custom_prism_outset_8) - offsetof(ShaderInjectData, custom_prism_inset_0)
                    == 26 * sizeof(float),
                "the 27 custom Prism floats must be contiguous (copied at once)");
  std::memcpy(&shader_injection.custom_prism_inset_0, slot->values.data(), sizeof(slot->values));
}

inline bool IsPrismSeparator(char c) { return c == ',' || std::isspace(static_cast<unsigned char>(c)) != 0; }

// Reads 9 numbers between text and end (separated by commas or spaces, an "f" suffix allowed);
// returns the position after them, nullptr if there are fewer or one isn't finite (nan, inf,
// overflow). from_chars/to_chars: bounded and independent of the C locale.
inline const char* ParsePrismNumbers(const char* text, const char* end, float* out) {
  for (int i = 0; i < 9; ++i) {
    while (text < end && IsPrismSeparator(*text)) ++text;
    if (text < end && *text == '+') {
      ++text;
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

// A paste must give invertible, finite matrices (zeros or huge numbers would break Prism).
inline bool IsInvertible(const float* m) {
  const float determinant = m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6])
                            + m[2] * (m[3] * m[7] - m[4] * m[6]);
  return std::isfinite(determinant) && std::abs(determinant) >= 1e-6f;
}

// After an edit of a slot's text field: on success its matrices are saved and go live, otherwise
// the last valid ones stay. Each matrix must be invertible (a paste of zeros would turn Prism off).
inline void ReadText(size_t index) {
  Slot& slot = slots[index];
  const std::string_view text(slot.text.data());
  slot.ok = false;
  const std::string keep = (slot.valid ? ", the last valid primaries stay." : ".");
  if (text.find_first_not_of(" \t\r\n") == std::string_view::npos) {
    slot.status = "Field empty: paste the text of Copy HLSL here" + keep;
    return;
  }
  std::array<float, 27> values = {};
  for (size_t i = 0; i < kNames.size(); ++i) {
    const float* m = &values[i * 9];
    if (!ParsePrismMatrix(text, kNames[i], &values[i * 9])) {
      slot.status = std::string(kNames[i]) + " not found or incomplete" + keep;
      return;
    }
    if (!IsInvertible(m)) {
      slot.status = std::string(kNames[i]) + " can't be inverted (broken paste?)" + keep;
      return;
    }
  }
  slot.values = values;
  slot.valid = true;
  slot.ok = true;
  slot.status = "Custom primaries active.";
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
  Apply();
}

// At start: each slot's saved numbers, shown in its text field in the tool's format.
inline void Load() {
  for (size_t index = 0; index < slots.size(); ++index) {
    Slot& slot = slots[index];
    std::array<float, 27> values = {};
    bool complete = true;
    for (size_t i = 0; i < kNames.size() && complete; ++i) {
      std::array<char, 512> numbers = {};
      size_t size = numbers.size() - 1u;  // the last char stays the terminator
      if (!reshade::get_config_value(nullptr, renodx::utils::settings::global_name.c_str(), kKeys[index][i],
                                     numbers.data(), &size)) {
        complete = false;
      } else if (ParsePrismNumbers(numbers.data(), numbers.data() + std::strlen(numbers.data()), &values[i * 9])
                     == nullptr
                 || !IsInvertible(&values[i * 9])) {
        slot.status = "Saved custom primaries unreadable, paste them again.";
        complete = false;
      }
    }
    if (!complete) continue;
    std::string text;
    for (size_t i = 0; i < kNames.size(); ++i) {
      text += "static const float3x3 " + std::string(kNames[i]) + " = {\n";
      for (int j = 0; j < 9; ++j) {
        text += (j % 3 == 0 ? "  " : ", ");
        AppendPrismNumber(&text, values[i * 9 + j]);
        text += 'f';
        if (j % 3 == 2) {
          text += (j < 8 ? ",\n" : "\n");
        }
      }
      text += "};\n\n";
    }
    slot.text[text.copy(slot.text.data(), slot.text.size() - 1u)] = '\0';
    slot.values = values;
    slot.valid = true;
    slot.ok = true;
    slot.status = "Custom primaries active.";
  }
  Apply();
}

// Menu: the active slot's tool link, text field and status.
inline void Draw() {
  Slot* slot = ActiveSlot();
  if (slot == nullptr) return;
  if (ImGui::Button("Open Prism Primary Tool")) {
    renodx::utils::platform::LaunchURL(kToolUrl);
  }
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip("%s", kToolUrl);
  }
  ImGui::SameLine();
  ImGui::TextDisabled("Set it up there, press Copy HLSL and paste the text below.");
  const size_t index = static_cast<size_t>(slot - slots.data());
  if (ImGui::InputTextMultiline(index == 0u ? "##PrismCustomHlsl1" : "##PrismCustomHlsl2", slot->text.data(),
                                slot->text.size(), ImVec2(-FLT_MIN, ImGui::GetTextLineHeightWithSpacing() * 10.f))) {
    ReadText(index);
  }
  ImGui::TextColored(slot->ok ? ImVec4(0.5f, 0.9f, 0.5f, 1.f) : ImVec4(1.f, 0.6f, 0.4f, 1.f), "%s",
                     slot->status.c_str());
  if (!slot->valid) {
    ImGui::TextDisabled("Until then Prism runs with the BT.2020 primaries.");
  }
}

}  // namespace prism_custom
