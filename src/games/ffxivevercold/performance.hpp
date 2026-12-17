/*
 * Performance page of the menu: GPU (and CPU) time of the mod's passes, measured with D3D11
 * timestamp queries like ReShade's statistics for its effects.
 *
 * Two kinds of rows:
 *   - mod passes: the mod's own compute passes and copies (Scope around the call),
 *   - game passes with the mod's shader: the game's draw the mod replaces (TimeDraws: from its
 *     on_draw to its on_drawn). Their time includes what the game would draw anyway; compare with
 *     the feature off to see the mod's share.
 * Draws are timed separately and summed per row: many small draws (lights) overlap on the GPU, so
 * their sum is an estimate, like ReShade's numbers.
 *
 * Measured only while the page is open or a recording runs: no queries otherwise. A frame's queries
 * are read FRAME_LATENCY frames later without waiting (GetData with DONOTFLUSH); a frame whose
 * queries aren't ready by then, or that the GPU marks disjoint, is dropped.
 * Recording writes one CSV line per measured frame next to the add-on (for benchmark runs).
 */

#pragma once

#include <Windows.h>

#include <d3d11.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <deps/imgui/imgui.h>
#include <include/reshade.hpp>

namespace performance {

using Microsoft::WRL::ComPtr;

enum Id : uint32_t {
  // Mod passes
  AMBIENT_OCCLUSION,
  SKY_OCCLUSION,
  GLOBAL_ILLUMINATION,
  SCREEN_SPACE_REFLECTIONS,
  GI_SSR_INPUTS,
  BLOOM,
  MOTION_BLUR,
  SCENE_FINISH,
  // Game passes with the mod's shader
  SUN_LIGHT,
  POINT_LIGHTS,
  BACKGROUND_COMPOSITE,
  FOG,
  TONE_MAP,
  COLOR_GRADING,
  WATER_REFLECTIONS,
  ID_COUNT,
};
inline constexpr uint32_t FIRST_GAME_PASS = SUN_LIGHT;

struct Row {
  const char* name;
  const char* tooltip;
};
inline constexpr std::array<Row, ID_COUNT> ROWS = {{
    {"Ambient Occlusion", "Full res AO passes (main, denoise, temporal) and the game's AO main pass (half res GT-VBAO when the mod replaces it)."},
    {"Sky Occlusion", "Height maps from the sun shadow cascades and the sky visibility pass."},
    {"Global Illumination", "Bounce light passes and their composite into the light buffer."},
    {"Screen Space Reflections", "Hi-Z, trace, resolve, temporal and blur passes."},
    {"GI / SSR Inputs", "Copy of the scene (with mips) and of the view positions for next frame."},
    {"Bloom", "Bloom pyramid (Glare, Convolution) plus the game's bright pass and merge with the mod's shaders."},
    {"Motion Blur", "Camera velocity pass (the blur itself runs in the tone map)."},
    {"Sharpening / Grain / ReShade Before UI", "Passes after the scene is copied into the back buffer."},
    {"Sun Light", "The game's sun light draws with the mod's shaders (diffuse BRDF, contact shadows)."},
    {"Point Lights", "The game's light draws with the mod's shaders (diffuse BRDF, contact shadows, sky occlusion). Many small draws: an estimate."},
    {"Background Composite", "The game's composite draw (the mod's copy with SSR or the A/B test)."},
    {"Fog", "The game's fog draw and the scene copy for Fog Hue Preservation."},
    {"Tone Map", "The game's tone map draw with the mod's shader (tone mapping, motion blur, debug views)."},
    {"Color Grading", "The game's color grading LUT draw with the mod's shader."},
    {"Water Reflections", "The game's water reflection trace and mix draws."},
}};

inline constexpr uint32_t FRAME_LATENCY = 4u;       // frames in flight before a frame is read back
inline constexpr uint32_t MAX_TIMESTAMPS = 4096u;   // per frame; scopes beyond it aren't timed
inline constexpr double DISPLAY_INTERVAL_S = 0.5;  // the page's numbers are averages over this long

inline HMODULE addon_module = nullptr;  // recordings go next to the add-on

namespace internal {

struct Interval {
  Id id;
  uint32_t first_query;  // begin; end is the next query
  bool ended;
};

struct Frame {
  ComPtr<ID3D11Query> disjoint;
  ComPtr<ID3D11Query> frame_begin;
  ComPtr<ID3D11Query> frame_end;
  std::vector<ComPtr<ID3D11Query>> timestamps;
  std::vector<Interval> intervals;
  uint32_t used_timestamps = 0u;
  bool recording = false;  // queries issued, frame not ended yet
  bool pending = false;    // ended, waiting for the GPU
};

struct Window {
  std::array<double, ID_COUNT> gpu_sum_ms = {};
  std::array<double, ID_COUNT> gpu_max_ms = {};
  std::array<double, ID_COUNT> cpu_sum_ms = {};
  std::array<uint32_t, ID_COUNT> scopes = {};
  double frame_sum_ms = 0.;
  double frame_max_ms = 0.;
  uint32_t frames = 0u;
};

struct State {
  ID3D11Device* device = nullptr;
  ComPtr<ID3D11DeviceContext> context;  // immediate context: the only one the game draws with
  std::array<Frame, FRAME_LATENCY + 1u> frames;
  uint32_t current = 0u;
  bool measuring = false;
  int pending_draw = -1;  // TimeDraws: begin query of the draw between on_draw and on_drawn
  Id pending_draw_id = AMBIENT_OCCLUSION;
  std::array<double, ID_COUNT> cpu_frame_ms = {};  // this frame's CPU time, added when it is read back
  Window window;
  Window shown;  // last complete window, drawn by the page
  std::chrono::steady_clock::time_point window_start = std::chrono::steady_clock::now();
  // Recording
  std::ofstream csv;
  std::filesystem::path csv_path;
  Window recorded;
  std::chrono::steady_clock::time_point recording_start;
  bool has_recording = false;
};
inline State state;

inline uint64_t last_page_view_ms = 0u;  // GetTickCount64 of the last draw of the page

inline Frame* RecordingFrame(ID3D11DeviceContext* context) {
  if (!state.measuring || context != state.context.Get()) return nullptr;
  Frame& frame = state.frames[state.current];
  return frame.recording ? &frame : nullptr;
}

inline ID3D11Query* Timestamp(Frame* frame, uint32_t index) {
  if (index >= frame->timestamps.size()) {
    const D3D11_QUERY_DESC desc = {.Query = D3D11_QUERY_TIMESTAMP, .MiscFlags = 0u};
    ComPtr<ID3D11Query> query;
    if (FAILED(state.device->CreateQuery(&desc, &query))) return nullptr;
    frame->timestamps.push_back(query);
  }
  return frame->timestamps[index].Get();
}

// Begin of an interval: its index (or -1 when not measured).
inline int Begin(ID3D11DeviceContext* context, Id id) {
  Frame* frame = RecordingFrame(context);
  if (frame == nullptr || frame->used_timestamps + 2u > MAX_TIMESTAMPS) return -1;
  ID3D11Query* begin = Timestamp(frame, frame->used_timestamps);
  if (begin == nullptr || Timestamp(frame, frame->used_timestamps + 1u) == nullptr) return -1;
  context->End(begin);
  frame->intervals.push_back({.id = id, .first_query = frame->used_timestamps, .ended = false});
  frame->used_timestamps += 2u;
  return static_cast<int>(frame->intervals.size() - 1u);
}

inline void End(ID3D11DeviceContext* context, int interval) {
  if (interval < 0) return;
  Frame* frame = RecordingFrame(context);
  if (frame == nullptr || static_cast<size_t>(interval) >= frame->intervals.size()) return;
  auto& entry = frame->intervals[interval];
  if (entry.ended) return;
  context->End(frame->timestamps[entry.first_query + 1u].Get());
  entry.ended = true;
}

inline double Ms(uint64_t ticks, uint64_t frequency) {
  return static_cast<double>(ticks) * 1000. / static_cast<double>(frequency);
}

// Reads a pending frame back if the GPU is done with it; false while it isn't.
inline bool Resolve(Frame* frame) {
  D3D11_QUERY_DATA_TIMESTAMP_DISJOINT disjoint = {};
  const HRESULT ready = state.context->GetData(frame->disjoint.Get(), &disjoint, sizeof(disjoint), D3D11_ASYNC_GETDATA_DONOTFLUSH);
  if (ready == S_FALSE) return false;
  frame->pending = false;
  if (FAILED(ready) || disjoint.Disjoint || disjoint.Frequency == 0u) return true;

  uint64_t frame_begin = 0u;
  uint64_t frame_end = 0u;
  if (state.context->GetData(frame->frame_begin.Get(), &frame_begin, sizeof(frame_begin), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK
      || state.context->GetData(frame->frame_end.Get(), &frame_end, sizeof(frame_end), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) {
    return true;
  }
  std::array<double, ID_COUNT> gpu_ms = {};
  std::array<uint32_t, ID_COUNT> scopes = {};
  for (const auto& interval : frame->intervals) {
    uint64_t begin = 0u;
    uint64_t end = 0u;
    if (state.context->GetData(frame->timestamps[interval.first_query].Get(), &begin, sizeof(begin), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK
        || state.context->GetData(frame->timestamps[interval.first_query + 1u].Get(), &end, sizeof(end), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK
        || end < begin) {
      continue;
    }
    gpu_ms[interval.id] += Ms(end - begin, disjoint.Frequency);
    ++scopes[interval.id];
  }
  const double frame_ms = (frame_end > frame_begin ? Ms(frame_end - frame_begin, disjoint.Frequency) : 0.);

  auto add = [&](Window* window) {
    for (uint32_t id = 0u; id < ID_COUNT; ++id) {
      window->gpu_sum_ms[id] += gpu_ms[id];
      window->gpu_max_ms[id] = std::max(window->gpu_max_ms[id], gpu_ms[id]);
      window->scopes[id] += scopes[id];
    }
    window->frame_sum_ms += frame_ms;
    window->frame_max_ms = std::max(window->frame_max_ms, frame_ms);
    ++window->frames;
  };
  add(&state.window);
  if (state.csv.is_open()) {
    add(&state.recorded);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - state.recording_start).count();
    state.csv << seconds << ',' << frame_ms;
    for (const double ms : gpu_ms) {
      state.csv << ',' << ms;
    }
    state.csv << '\n';
  }
  return true;
}

inline void Reset() {
  state.csv.close();
  state.device = nullptr;
  state.context.Reset();
  state.frames = {};
  state.current = 0u;
  state.measuring = false;
  state.pending_draw = -1;
}

inline void OnPresent(reshade::api::command_queue* queue, reshade::api::swapchain*, const reshade::api::rect*,
                      const reshade::api::rect*, uint32_t, const reshade::api::rect*) {
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(queue->get_immediate_command_list()->get_native());
  ComPtr<ID3D11Device> device;
  context->GetDevice(&device);
  if (device.Get() != state.device) {
    Reset();
    state.device = device.Get();
    state.context = context;
  }

  // End the frame that was recorded.
  Frame& frame = state.frames[state.current];
  if (frame.recording) {
    for (auto& interval : frame.intervals) {
      if (!interval.ended) {  // a draw whose on_drawn never came: close it here
        context->End(frame.timestamps[interval.first_query + 1u].Get());
        interval.ended = true;
      }
    }
    context->End(frame.frame_end.Get());
    context->End(frame.disjoint.Get());
    frame.recording = false;
    frame.pending = true;
  }
  state.pending_draw = -1;

  // Read back the frames the GPU finished, oldest first.
  for (uint32_t age = FRAME_LATENCY; age >= 1u; --age) {
    Frame& old = state.frames[(state.current + state.frames.size() - age) % state.frames.size()];
    if (old.pending) {
      Resolve(&old);
    }
  }
  // CPU time belongs to the frame just ended; the window is averaged over the same span anyway.
  for (uint32_t id = 0u; id < ID_COUNT; ++id) {
    state.window.cpu_sum_ms[id] += state.cpu_frame_ms[id];
    if (state.csv.is_open()) {
      state.recorded.cpu_sum_ms[id] += state.cpu_frame_ms[id];
    }
  }
  state.cpu_frame_ms = {};

  const auto now = std::chrono::steady_clock::now();
  if (std::chrono::duration<double>(now - state.window_start).count() >= DISPLAY_INTERVAL_S) {
    state.shown = state.window;
    state.window = {};
    state.window_start = now;
  }

  // Next frame: measured while the page is open (it is drawn every frame then) or while recording.
  state.measuring = (GetTickCount64() - last_page_view_ms < 1000u) || state.csv.is_open();
  state.current = (state.current + 1u) % state.frames.size();
  Frame& next = state.frames[state.current];
  if (!state.measuring || next.pending) return;  // the GPU is more than FRAME_LATENCY frames behind
  if (next.disjoint == nullptr) {
    const D3D11_QUERY_DESC disjoint_desc = {.Query = D3D11_QUERY_TIMESTAMP_DISJOINT, .MiscFlags = 0u};
    const D3D11_QUERY_DESC timestamp_desc = {.Query = D3D11_QUERY_TIMESTAMP, .MiscFlags = 0u};
    if (FAILED(state.device->CreateQuery(&disjoint_desc, &next.disjoint))
        || FAILED(state.device->CreateQuery(&timestamp_desc, &next.frame_begin))
        || FAILED(state.device->CreateQuery(&timestamp_desc, &next.frame_end))) {
      next.disjoint.Reset();
      return;
    }
  }
  next.intervals.clear();
  next.used_timestamps = 0u;
  context->Begin(next.disjoint.Get());
  context->End(next.frame_begin.Get());
  next.recording = true;
}

inline void OnDestroyDevice(reshade::api::device* device) {
  if (reinterpret_cast<ID3D11Device*>(device->get_native()) == state.device) {
    Reset();
  }
}

inline void StartRecording() {
  if (state.csv.is_open()) return;
  std::array<wchar_t, MAX_PATH> module_path = {};
  GetModuleFileNameW(addon_module, module_path.data(), static_cast<DWORD>(module_path.size()));
  const std::time_t now = std::time(nullptr);
  std::tm local = {};
  localtime_s(&local, &now);
  std::array<char, 32> stamp = {};
  std::strftime(stamp.data(), stamp.size(), "%Y-%m-%d_%H-%M-%S", &local);
  const std::filesystem::path stem = std::filesystem::path(module_path.data()).stem();
  state.csv_path = std::filesystem::path(module_path.data()).parent_path() / (stem.string() + "-performance-" + stamp.data() + ".csv");
  state.csv.open(state.csv_path);
  if (!state.csv.is_open()) return;
  state.csv << "seconds,frame_gpu_ms";
  for (const auto& row : ROWS) {
    state.csv << ',' << row.name;
  }
  state.csv << '\n';
  state.recorded = {};
  state.recording_start = std::chrono::steady_clock::now();
  state.has_recording = true;
}

inline void StopRecording() {
  state.csv.close();
}

}  // namespace internal

// A mod pass: GPU and CPU time from construction to destruction.
struct Scope {
  ID3D11DeviceContext* context;
  Id id;
  int interval;
  std::chrono::steady_clock::time_point cpu_start;

  Scope(reshade::api::command_list* cmd_list, Id scope_id)
      : context(reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native())),
        id(scope_id),
        interval(internal::Begin(context, scope_id)),
        cpu_start(std::chrono::steady_clock::now()) {}
  Scope(const Scope&) = delete;
  Scope& operator=(const Scope&) = delete;
  ~Scope() {
    if (interval < 0) return;
    internal::End(context, interval);
    internal::state.cpu_frame_ms[id] += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - cpu_start).count();
  }
};

// A game draw the mod replaces: timed from its on_draw (after the existing callback, which may run
// mod passes with their own Scope) to its on_drawn (before the existing callback).
template <typename CustomShader>
void TimeDraws(CustomShader* shader, Id id) {
  shader->on_draw = [id, on_draw = std::move(shader->on_draw)](reshade::api::command_list* cmd_list) {
    if (on_draw && !on_draw(cmd_list)) return false;
    auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
    internal::End(context, internal::state.pending_draw);  // one without its on_drawn
    internal::state.pending_draw = internal::Begin(context, id);
    return true;
  };
  shader->on_drawn = [on_drawn = std::move(shader->on_drawn)](reshade::api::command_list* cmd_list) {
    internal::End(reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native()), internal::state.pending_draw);
    internal::state.pending_draw = -1;
    if (on_drawn) {
      on_drawn(cmd_list);
    }
  };
}

// The page: one row per pass, averaged over DISPLAY_INTERVAL_S.
inline void Draw(reshade::api::effect_runtime*) {
  using internal::state;
  internal::last_page_view_ms = GetTickCount64();
  const auto& shown = state.shown;

  if (state.device == nullptr || shown.frames == 0u) {
    ImGui::TextWrapped("Measuring... (starts when this page is open)");
    return;
  }
  const double frames = static_cast<double>(shown.frames);
  const double frame_ms = shown.frame_sum_ms / frames;
  double mod_ms = 0.;
  for (uint32_t id = 0u; id < ID_COUNT; ++id) {
    if (id < FIRST_GAME_PASS) {
      mod_ms += shown.gpu_sum_ms[id] / frames;
    }
  }
  ImGui::Text("GPU frame: %.2f ms (%.0f fps on the GPU)", frame_ms, (frame_ms > 0. ? 1000. / frame_ms : 0.));
  ImGui::Text("Mod passes: %.2f ms (%.1f %%)", mod_ms, (frame_ms > 0. ? mod_ms * 100. / frame_ms : 0.));
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip("Only the mod's own passes. The game passes below include what the game would draw anyway.");
  }

  auto draw_table = [](const char* table_id, const internal::Window& window, uint32_t first, uint32_t last) {
    if (!ImGui::BeginTable(table_id, 5, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg | ImGuiTableFlags_NoSavedSettings)) return;
    ImGui::TableSetupColumn("Pass", ImGuiTableColumnFlags_WidthStretch, 0.4f);
    ImGui::TableSetupColumn("GPU ms", ImGuiTableColumnFlags_WidthStretch, 0.13f);
    ImGui::TableSetupColumn("Max", ImGuiTableColumnFlags_WidthStretch, 0.13f);
    ImGui::TableSetupColumn("Share", ImGuiTableColumnFlags_WidthStretch, 0.2f);
    ImGui::TableSetupColumn("CPU ms", ImGuiTableColumnFlags_WidthStretch, 0.14f);
    ImGui::TableHeadersRow();
    const double window_frames = std::max(static_cast<double>(window.frames), 1.);
    const double window_frame_ms = window.frame_sum_ms / window_frames;
    for (uint32_t id = first; id < last; ++id) {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      const bool active = window.scopes[id] != 0u;
      if (active) {
        ImGui::TextUnformatted(ROWS[id].name);
      } else {
        ImGui::TextDisabled("%s", ROWS[id].name);
      }
      if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s", ROWS[id].tooltip);
      }
      if (!active) {
        ImGui::TableNextColumn();
        ImGui::TextDisabled("off");
        continue;
      }
      const double ms = window.gpu_sum_ms[id] / window_frames;
      ImGui::TableNextColumn();
      ImGui::Text("%.3f", ms);
      ImGui::TableNextColumn();
      ImGui::Text("%.3f", window.gpu_max_ms[id]);
      ImGui::TableNextColumn();
      const float share = (window_frame_ms > 0. ? static_cast<float>(ms / window_frame_ms) : 0.f);
      std::array<char, 16> label = {};
      std::snprintf(label.data(), label.size(), "%.1f %%", share * 100.f);
      ImGui::ProgressBar(std::clamp(share, 0.f, 1.f), ImVec2(-1.f, 0.f), label.data());
      ImGui::TableNextColumn();
      if (id < FIRST_GAME_PASS) {
        ImGui::Text("%.3f", window.cpu_sum_ms[id] / window_frames);
      } else {
        ImGui::TextDisabled("-");
      }
    }
    ImGui::EndTable();
  };

  ImGui::SeparatorText("Mod Passes");
  draw_table("mod_passes", shown, 0u, FIRST_GAME_PASS);
  ImGui::SeparatorText("Game Passes With the Mod's Shaders");
  ImGui::TextDisabled("Includes the game's own cost: compare with the feature off.");
  draw_table("game_passes", shown, FIRST_GAME_PASS, ID_COUNT);

  ImGui::SeparatorText("Recording");
  ImGui::TextWrapped("Writes every measured frame to a CSV file next to the add-on, also with the menu closed (e.g. for a benchmark run).");
  if (state.csv.is_open()) {
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - state.recording_start).count();
    std::array<char, 64> label = {};
    std::snprintf(label.data(), label.size(), "Stop recording (%.0f s, %u frames)", seconds, state.recorded.frames);
    if (ImGui::Button(label.data())) {
      internal::StopRecording();
    }
  } else if (ImGui::Button("Start recording")) {
    internal::StartRecording();
  }
  if (state.has_recording && !state.csv.is_open()) {
    if (state.recorded.frames == 0u) {
      ImGui::TextDisabled("No frames recorded.");
    } else {
      const std::string path = state.csv_path.string();
      ImGui::TextWrapped("Saved: %s", path.c_str());
      if (ImGui::IsItemHovered()) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        ImGui::SetTooltip("Click to copy the path");
        if (ImGui::IsItemClicked()) {
          ImGui::SetClipboardText(path.c_str());
        }
      }
      const double recorded_frames = static_cast<double>(state.recorded.frames);
      ImGui::Text("Average over %u frames: GPU frame %.2f ms", state.recorded.frames, state.recorded.frame_sum_ms / recorded_frames);
      draw_table("recorded_mod_passes", state.recorded, 0u, FIRST_GAME_PASS);
      draw_table("recorded_game_passes", state.recorded, FIRST_GAME_PASS, ID_COUNT);
    }
  }
}

inline void Use(DWORD fdw_reason) {
  switch (fdw_reason) {
    case DLL_PROCESS_ATTACH:
      reshade::register_event<reshade::addon_event::present>(internal::OnPresent);
      reshade::register_event<reshade::addon_event::destroy_device>(internal::OnDestroyDevice);
      break;
    case DLL_PROCESS_DETACH:
      reshade::unregister_event<reshade::addon_event::present>(internal::OnPresent);
      reshade::unregister_event<reshade::addon_event::destroy_device>(internal::OnDestroyDevice);
      internal::StopRecording();
      break;
  }
}

}  // namespace performance
