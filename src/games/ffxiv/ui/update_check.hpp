/*
 * Update check, opt-in: on the first menu open the Info page asks once (Yes/No, a yellow dot on the
 * Info button until answered). With Yes the add-on asks GitHub once per game start, on a
 * background thread, for the releases of the fork and compares the newest ffxiv-v* tag with its own
 * version; a newer one puts a green dot on the Info button and a link to the release on the Info
 * page. Nothing but the request itself is sent, and a failed request stays quiet.
 * The own version comes from release_version.h, which the release workflow writes before the build
 * (.github/workflows/release-ffxiv.yml); local builds have none and show "dev build".
 */

#pragma once

#include <Windows.h>

#include <winhttp.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <memory>
#include <string>
#include <string_view>

#include <deps/imgui/imgui.h>

#include "../../../utils/platform.hpp"
#include "../../../utils/settings.hpp"

#if __has_include("../release_version.h")
#include "../release_version.h"
#endif
#ifndef RENODX_FFXIV_VERSION
#define RENODX_FFXIV_VERSION ""
#endif

#pragma comment(lib, "winhttp.lib")

namespace update_check {

inline constexpr std::string_view kVersion = RENODX_FFXIV_VERSION;  // empty: local build
inline constexpr std::string_view kTagPrefix = "ffxiv-v";
inline constexpr const char* kReleaseUrl = "https://github.com/ELITExTB/renodx/releases/tag/ffxiv-v";
// All releases, not releases/latest: the fork also publishes releases of other games.
inline constexpr wchar_t kHost[] = L"api.github.com";
inline constexpr wchar_t kPath[] = L"/repos/ELITExTB/renodx/releases?per_page=100";
inline constexpr size_t kMaxBytes = 8u << 20;
inline constexpr const char* kExplanation =
    "Asks GitHub once per game start whether a newer release of this mod exists. Nothing else is sent.";
inline const ImVec4 kQuestionColor = {1.f, 0.82f, 0.f, 1.f};
inline const ImVec4 kAvailableColor = {0.31f, 0.86f, 0.39f, 1.f};

enum class State : int { kIdle, kChecking, kDone, kFailed };
inline std::atomic<State> state = State::kIdle;
inline std::string latest;  // newest release ("1.15.0"); written by the thread before it sets kDone
// Atomic only to not depend on the present callback and the overlay sharing a thread.
inline std::atomic<bool> asked = false;
inline std::atomic<bool> enabled = false;

using Version = std::array<int, 3>;

// "1.14.0" -> {1, 14, 0}; false unless it is exactly three numbers.
inline bool ParseVersion(std::string_view text, Version* version) {
  const char* position = text.data();
  const char* end = text.data() + text.size();
  for (size_t index = 0; index < version->size(); ++index) {
    if (index != 0) {
      if (position == end || *position != '.') return false;
      ++position;
    }
    if (position == end || *position < '0' || *position > '9') return false;  // from_chars takes "-0"
    const auto [next, error] = std::from_chars(position, end, (*version)[index]);
    if (error != std::errc()) return false;
    position = next;
  }
  return position == end;
}

inline bool IsNewer(std::string_view candidate, std::string_view current) {
  Version candidate_version = {};
  Version current_version = {};
  return ParseVersion(candidate, &candidate_version) && ParseVersion(current, &current_version)
         && candidate_version > current_version;
}

// Asks GitHub for the releases and keeps the newest ffxiv-v* version. Any failure (offline,
// timeout, rate limit, not 200) ends as kFailed. The thread holds a reference to the add-on
// module, so an unload waits until it is done.
inline DWORD WINAPI Run(LPVOID module) {
  // Own scope: FreeLibraryAndExitThread ends the thread without running destructors.
  {
    using InternetHandle = std::unique_ptr<void, decltype(&WinHttpCloseHandle)>;
    std::string body;
    const InternetHandle session(WinHttpOpen(L"RenoDX-FFXIV-UpdateCheck", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                             WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0),
                                 &WinHttpCloseHandle);
    if (session) {
      WinHttpSetTimeouts(session.get(), 5000, 5000, 5000, 10000);
      const InternetHandle connection(WinHttpConnect(session.get(), kHost, INTERNET_DEFAULT_HTTPS_PORT, 0),
                                      &WinHttpCloseHandle);
      const InternetHandle request(
          (connection ? WinHttpOpenRequest(connection.get(), L"GET", kPath, nullptr, WINHTTP_NO_REFERER,
                                           WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                      : nullptr),
          &WinHttpCloseHandle);
      DWORD status = 0u;
      DWORD status_size = sizeof(status);
      if (request
          && WinHttpSendRequest(request.get(), L"Accept: application/vnd.github+json\r\n", static_cast<DWORD>(-1),
                                WINHTTP_NO_REQUEST_DATA, 0, 0, 0)
          && WinHttpReceiveResponse(request.get(), nullptr)
          && WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                 WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size, WINHTTP_NO_HEADER_INDEX)
          && status == 200u) {
        // A transfer cut off by an error counts as failed; one cut off at kMaxBytes keeps what arrived
        // (newest releases come first).
        while (body.size() < kMaxBytes) {
          DWORD available = 0u;
          if (!WinHttpQueryDataAvailable(request.get(), &available)) {
            body.clear();
            break;
          }
          if (available == 0u) break;
          const size_t offset = body.size();
          const DWORD chunk = static_cast<DWORD>(std::min<size_t>(available, kMaxBytes - offset));
          body.resize(offset + chunk);
          DWORD read = 0u;
          if (!WinHttpReadData(request.get(), body.data() + offset, chunk, &read)) {
            body.clear();
            break;
          }
          body.resize(offset + read);
          if (read == 0u) break;
        }
      }
    }

    // Every "tag_name": "ffxiv-v..." of the JSON that isn't a pre-release. Quotes inside JSON
    // strings are escaped, so a release text can't fake a key. GitHub lists "prerelease" after
    // "tag_name" and before the release text, so the next "prerelease" key is this release's.
    constexpr std::string_view kKey = "\"tag_name\"";
    constexpr std::string_view kPrereleaseKey = "\"prerelease\"";
    const std::string_view json = body;
    auto skip_spaces = [&json](size_t position) {
      while (position < json.size()
             && (json[position] == ' ' || json[position] == '\t' || json[position] == '\r' || json[position] == '\n')) {
        ++position;
      }
      return position;
    };
    std::string newest;
    Version newest_version = {-1, -1, -1};
    for (size_t found = json.find(kKey); found != std::string_view::npos; found = json.find(kKey, found + kKey.size())) {
      size_t position = skip_spaces(found + kKey.size());
      if (position >= json.size() || json[position] != ':') continue;
      position = skip_spaces(position + 1);
      if (position >= json.size() || json[position] != '"') continue;
      const size_t close = json.find('"', position + 1);
      if (close == std::string_view::npos) break;
      const std::string_view tag = json.substr(position + 1, close - position - 1);
      if (!tag.starts_with(kTagPrefix)) continue;
      // Only within this release (up to the next tag_name), and only as a key (followed by ':').
      const size_t release_end = json.find(kKey, close);
      if (const size_t prerelease = json.find(kPrereleaseKey, close); prerelease < release_end) {
        const size_t colon = skip_spaces(prerelease + kPrereleaseKey.size());
        if (colon < json.size() && json[colon] == ':') {
          const size_t value = skip_spaces(colon + 1);
          if (json.substr(value, 4) == "true") continue;
        }
      }
      const std::string_view version_text = tag.substr(kTagPrefix.size());
      Version version = {};
      if (ParseVersion(version_text, &version) && version > newest_version) {
        newest_version = version;
        newest.assign(version_text);
      }
    }

    latest = newest;
    state.store((newest.empty() ? State::kFailed : State::kDone), std::memory_order_release);
  }
  FreeLibraryAndExitThread(static_cast<HMODULE>(module), 0u);
}

// Once per game start (no-op until the player opted in, and after the first start).
inline void Start() {
  if (!enabled || state.load(std::memory_order_relaxed) != State::kIdle) return;  // plain load every frame
  State expected = State::kIdle;
  if (!state.compare_exchange_strong(expected, State::kChecking)) return;
  HMODULE module = nullptr;
  if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&Run), &module)) {
    state = State::kFailed;
    return;
  }
  HANDLE thread = CreateThread(nullptr, 0u, Run, module, 0u, nullptr);
  if (thread == nullptr) {
    FreeLibrary(module);
    state = State::kFailed;
    return;
  }
  CloseHandle(thread);
}

inline void Load() {
  asked = renodx::utils::settings::ReadGlobalString("UpdateCheckAsked") == "1";
  enabled = asked && renodx::utils::settings::ReadGlobalString("UpdateCheck") == "1";
}

// Marker on the Info button (menu::info_badge): 1 = question not answered yet, 2 = update available.
inline int Badge() {
  if (!asked) return 1;
  if (enabled && state.load(std::memory_order_acquire) == State::kDone && IsNewer(latest, kVersion)) return 2;
  return 0;
}

// The Updates block at the top of the Info page.
inline void Draw() {
  auto set_enabled = [](bool value) {
    asked = true;
    enabled = value;
    renodx::utils::settings::WriteGlobalString("UpdateCheckAsked", "1");
    renodx::utils::settings::WriteGlobalString("UpdateCheck", (value ? "1" : "0"));
    Start();
  };

  ImGui::SeparatorText("Updates");
  if (!asked) {
    ImGui::TextColored(kQuestionColor, "Check for updates?");
    ImGui::TextWrapped("%s You can change this here at any time.", kExplanation);
    if (ImGui::Button("Yes")) {
      set_enabled(true);
    }
    ImGui::SameLine();
    if (ImGui::Button("No")) {
      set_enabled(false);
    }
    return;
  }

  bool value = enabled;
  if (ImGui::Checkbox("Check for updates", &value)) {
    set_enabled(value);
  }
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip("%s", kExplanation);
  }
  if (!enabled) return;
  ImGui::SameLine();
  switch (state.load(std::memory_order_acquire)) {
    case State::kDone:
      if (IsNewer(latest, kVersion)) {
        ImGui::TextColored(kAvailableColor, "v%s available", latest.c_str());
      } else if (kVersion.empty()) {
        ImGui::TextDisabled("Latest release: v%s (this is a local build)", latest.c_str());
      } else {
        ImGui::TextDisabled("Up to date");
        break;
      }
      // On its own line: next to the text it was cut off in a narrow window.
      if (ImGui::Button("Open release page")) {
        renodx::utils::platform::LaunchURL(kReleaseUrl, latest);
      }
      break;
    case State::kFailed:
      ImGui::TextDisabled("Couldn't reach GitHub");
      ImGui::SameLine();
      if (ImGui::SmallButton("Retry")) {
        // The thread has finished (it sets kFailed last), so the check can start again.
        state = State::kIdle;
        Start();
      }
      break;
    default:
      ImGui::TextDisabled("Checking...");
      break;
  }
}

}  // namespace update_check
