/*
 * Copyright (C) 2026 ELITExTB
 * SPDX-License-Identifier: MIT
 *
 * Performance page of the menu: GPU (and CPU) time of the mod's passes, measured with D3D11
 * timestamp queries like ReShade's statistics for its effects.
 *
 * Two kinds of rows:
 *   - mod passes: the mod's own compute passes and copies (Scope around the call, only while the
 *     feature runs, so an inactive one shows "off"),
 *   - game passes: the game's draws, most with the mod's shader. Their time includes what the game
 *     would draw anyway; compare with the feature off to see the mod's share.
 * A few fullscreen draws are timed from their on_draw to their on_drawn (TimeDraws). The lights are
 * hundreds of small overlapping draws: timing each overstated them and needed the draw replay on
 * all of them, also with the page closed. They are timed as spans instead (TimeSpans: from the
 * first light draw to the next measured point), which may include a few of the game's draws after
 * the lights.
 *
 * Measured only while the page is open or a recording runs. A frame is read back without waiting
 * (GetData with DONOTFLUSH), in order, once all of its queries are done: drivers can report the
 * disjoint query before the timestamps, and taking that as done threw every frame away (Tom,
 * Dec 18: the page never started until a ReShade screenshot synced the GPU). A frame overdue by
 * then gets one Flush, one overdue for a second is dropped. Frames the GPU marks disjoint (its
 * clock changed) are still used and counted: dropping them left the page empty for good on GPUs
 * that change clocks every frame.
 * Recording writes one CSV line per measured frame next to the add-on (for benchmark runs).
 * The present callback of the game's window and the page run on the game's render thread (other
 * windows may present from other threads: they only touch an atomic counter). Only presents of the
 * window the page is drawn in count (Dalamud's windows outside the game have their own swapchains on the
 * game's device and stepped the frames too).
 */

#pragma once

#include <Windows.h>

#include <d3d11.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <cwchar>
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
  AO_CORTAO_MAIN,
  // Sky occlusion, split by pass
  SKY_BUILD,
  SKY_SCATTER,
  SKY_DOWNSAMPLE,
  SKY_SEARCH,
  GLOBAL_ILLUMINATION,
  // Screen space reflections, split by pass
  SSR_HIZ,
  SSR_TRACE,
  SSR_RESOLVE,
  SSR_TEMPORAL,
  SSR_BLUR,
  GI_SSR_INPUTS,
  BLOOM,
  MOTION_BLUR,
  DEPTH_OF_FIELD,
  LIGHT_SHAFTS,
  PUDDLES,
  RAIN_LIGHT,
  WATER_SKY,
  SCENE_FINISH,
  // Game passes
  AO_PASS,
  SUN_LIGHT,
  POINT_LIGHTS,
  BACKGROUND_COMPOSITE,
  FOG,
  BLOOM_PASSES,
  DEPTH_OF_FIELD_PASSES,
  TONE_MAP,
  COLOR_GRADING,
  WATER_REFLECTIONS,
  RAIN,
  ID_COUNT,
};
inline constexpr uint32_t FIRST_GAME_PASS = AO_PASS;

struct Row {
  const char* name;
  const char* tooltip;
};
inline constexpr std::array<Row, ID_COUNT> ROWS = {{
    {"Ambient Occlusion", "Full res AO passes (main, denoise, temporal), without CORTAO's main pass."},
    {"AO: CORTAO Main", "CORTAO's main pass (with its rays tested against the sky horizons when Sky Occlusion is on)."},
    {"Sky: Build", "Sky occlusion: the sky space matrices of the captured cascades (zeroed when not captured)."},
    {"Sky: Clear + Scatter", "Sky occlusion: clearing the two height maps and scattering the shadow atlas into them."},
    {"Sky: Downsample", "Sky occlusion: the max mips of both height maps."},
    {"Sky: Horizon Search", "Sky occlusion: the per pixel horizon search at half resolution."},
    {"Global Illumination", "Bounce light passes and their composite into the light buffer."},
    {"SSR: Hi-Z", "Screen space reflections: the Hi-Z pyramid of the view positions."},
    {"SSR: Trace", "Screen space reflections: the half res ray march."},
    {"SSR: Resolve", "Screen space reflections: the full res resolve of the traced rays."},
    {"SSR: Temporal", "Screen space reflections: the temporal accumulation."},
    {"SSR: Blur", "Screen space reflections: the two roughness blur passes."},
    {"GI / SSR Inputs", "Copy of the scene (with mips) and of the view positions for next frame."},
    {"Bloom", "The mod's bloom pyramid (Pyramid, Glare, Convolution)."},
    {"Motion Blur", "Camera velocity pass (the blur itself runs in the tone map)."},
    {"Depth of Field", "The mod's bokeh passes (only in cutscenes and group pose with depth of field)."},
    {"Light Shafts", "Light Shafts: the game's volume added up along the view, the copy of the scene and the draw over it."},
    {"Puddles / Snow", "Rain Puddles and Snow Cover: the maps of roofs, ground and water, the masks and the draws that put them into the G-buffer."},
    {"Rain / Snow Light", "Lit by Lamps: the lamps added up in a grid in front of the camera (only while it rains or snows)."},
    {"Water Sky", "Water Sky: the game's sky, stars and clouds drawn once more around the camera (only with water in the picture)."},
    {"Sharpening / Grain / ReShade Before UI", "Passes after the scene is copied into the back buffer."},
    {"AO Pass", "The game's half res AO pass (GT-VBAO when the mod replaces it, else vanilla)."},
    {"Sun Light", "The game's sun light draws with the mod's shaders (diffuse BRDF, contact shadows)."},
    {"Point Lights", "The game's light draws with the mod's shaders (diffuse BRDF, contact shadows, sky occlusion). A span from the first light draw to the next measured point: may include a few of the game's draws."},
    {"Background Composite", "The game's composite draw (the mod's copy with SSR, Multi-Bounce AO, Bent Normals or Specular Occlusion)."},
    {"Fog", "The game's fog draw and the scene copy for Fog Hue Preservation."},
    {"Bloom Bright Pass / Merge", "The game's bloom bright pass and merge with the mod's shaders (also with Vanilla bloom)."},
    {"Depth of Field Passes", "The game's depth of field draws: all its blurs with Vanilla, only the first and the last one with Bokeh."},
    {"Tone Map", "The game's tone map draw with the mod's shader (tone mapping, motion blur, debug views)."},
    {"Color Grading", "The game's color grading LUT draw with the mod's shader."},
    {"Water Reflections", "The game's water reflection trace and mix draws."},
    {"Rain / Snow", "The game's rain, splash and flake draws (the mod's copies with Dry Under Cover, Rain Ripples or Lit by Lamps)."},
}};

inline constexpr uint32_t FRAME_LATENCY = 4u;       // frames in flight before a frame should be read back
inline constexpr uint32_t MAX_TIMESTAMPS = 1024u;   // per frame; scopes beyond it aren't timed
inline constexpr double DISPLAY_INTERVAL_S = 0.5;  // the page's numbers are averages over this long
inline constexpr uint64_t DROP_AFTER_PRESENTS = 60u;  // a frame not done by then is given up

inline HMODULE addon_module = nullptr;  // recordings go next to the add-on

namespace internal {

struct Interval {
  Id id;
  uint32_t first_query;  // begin; end is the next query
  bool ended;            // one whose end never came (a draw without its on_drawn) is dropped
};

struct Frame {
  ComPtr<ID3D11Query> disjoint;
  ComPtr<ID3D11Query> frame_begin;
  ComPtr<ID3D11Query> frame_end;
  std::vector<ComPtr<ID3D11Query>> timestamps;
  std::vector<Interval> intervals;
  uint32_t used_timestamps = 0u;
  uint64_t sequence = 0u;      // read back in this order
  uint64_t ended_present = 0u;  // State::presents when it ended
  uint64_t recording_id = 0u;  // the recording it belongs to (0: none)
  std::chrono::steady_clock::time_point start;
  std::array<double, ID_COUNT> cpu_ms = {};
  bool recording = false;  // queries issued, frame not ended yet
  bool pending = false;    // ended, waiting for the GPU
  bool flushed = false;    // overdue, Flush issued once
};

struct Window {
  std::array<double, ID_COUNT> gpu_sum_ms = {};
  std::array<double, ID_COUNT> gpu_max_ms = {};
  std::array<double, ID_COUNT> cpu_sum_ms = {};
  std::array<uint32_t, ID_COUNT> scopes = {};
  double frame_sum_ms = 0.;
  double frame_max_ms = 0.;
  uint32_t frames = 0u;
  uint32_t disjoint_frames = 0u;  // used anyway, the GPU's clock changed during them
  uint32_t skipped_frames = 0u;   // not measured: the GPU was more than FRAME_LATENCY frames behind
  uint32_t dropped_frames = 0u;   // given up: not done DROP_AFTER_PRESENTS presents after they ended
  uint32_t other_presents = 0u;   // presents of other windows, ignored
  uint32_t started_frames = 0u;   // frames whose queries were issued
  uint32_t rejected_frames = 0u;  // read back but unusable (GetData failed, timestamps backwards or a jump)
};

struct State {
  ID3D11Device* device = nullptr;          // the game's device (not owned)
  ID3D11DeviceContext* context = nullptr;  // its immediate context, the only one the game draws with
  std::array<Frame, FRAME_LATENCY + 1u> frames;
  uint32_t current = 0u;
  uint64_t next_sequence = 1u;
  uint64_t presents = 0u;  // presents of the page's window
  bool measuring = false;
  int pending_draw = -1;  // TimeDraws: interval of the draw between on_draw and on_drawn
  int span = -1;          // TimeSpans: the open span's interval
  Id span_id = POINT_LIGHTS;
  std::array<double, ID_COUNT> cpu_frame_ms = {};  // CPU time of the frame being measured
  Window window;
  Window shown;  // last window with frames, drawn by the page
  std::chrono::steady_clock::time_point window_start = std::chrono::steady_clock::now();
  // Recording
  std::ofstream csv;
  std::filesystem::path csv_path;
  uint64_t recording_id = 0u;  // of the running recording (0: none)
  uint64_t last_recording_id = 0u;
  Window recorded;
  std::chrono::steady_clock::time_point recording_start;
  bool has_recording = false;
  bool recording_interrupted = false;  // stopped by a device change
};
inline State state;

inline std::atomic<uint64_t> last_page_view_ms = 0u;  // GetTickCount64 of the last draw of the page
inline std::atomic<void*> page_hwnd = nullptr;          // the window the page is drawn in
inline std::atomic<uint32_t> other_presents = 0u;       // presents of other windows (any thread)

inline Frame* RecordingFrame(ID3D11DeviceContext* context) {
  if (!state.measuring || context != state.context) return nullptr;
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

inline void End(ID3D11DeviceContext* context, int interval) {
  if (interval < 0) return;
  Frame* frame = RecordingFrame(context);
  if (frame == nullptr || static_cast<size_t>(interval) >= frame->intervals.size()) return;
  auto& entry = frame->intervals[interval];
  if (entry.ended) return;
  context->End(frame->timestamps[entry.first_query + 1u].Get());
  entry.ended = true;
}

// An open light span ends where the next measured point begins.
inline void CloseSpan(ID3D11DeviceContext* context) {
  if (context != state.context) return;  // a deferred context: the immediate one's span stays open
  End(context, state.span);
  state.span = -1;
}

// Begin of an interval: its index (or -1 when not measured).
inline int Begin(ID3D11DeviceContext* context, Id id) {
  CloseSpan(context);
  Frame* frame = RecordingFrame(context);
  if (frame == nullptr || frame->used_timestamps + 2u > MAX_TIMESTAMPS) return -1;
  ID3D11Query* begin = Timestamp(frame, frame->used_timestamps);
  if (begin == nullptr || Timestamp(frame, frame->used_timestamps + 1u) == nullptr) return -1;
  context->End(begin);
  frame->intervals.push_back({.id = id, .first_query = frame->used_timestamps, .ended = false});
  frame->used_timestamps += 2u;
  return static_cast<int>(frame->intervals.size() - 1u);
}

inline double Ms(uint64_t ticks, uint64_t frequency) {
  return static_cast<double>(ticks) * 1000. / static_cast<double>(frequency);
}

// Reads an ended frame back once the GPU is done with all of its queries; false while it isn't.
// The disjoint query alone doesn't say so: drivers can report it before the timestamps (Tom, Dec 18:
// every frame was thrown away like that, the page never started; a ReShade screenshot syncs the GPU
// and let one through). Stops at the first query that isn't done. flush: an overdue frame gets one
// Flush in case its queries weren't sent (the present sends them, so only insurance).
inline bool Resolve(Frame* frame, bool flush) {
  auto get = [frame, flush](ID3D11Query* query, void* data, UINT size) {
    const HRESULT result = state.context->GetData(query, data, size, D3D11_ASYNC_GETDATA_DONOTFLUSH);
    if (result == S_FALSE && flush && !frame->flushed) {
      state.context->Flush();
      frame->flushed = true;
    }
    return result;
  };
  D3D11_QUERY_DATA_TIMESTAMP_DISJOINT disjoint = {};
  uint64_t frame_begin = 0u;
  uint64_t frame_end = 0u;
  HRESULT result = get(frame->frame_end.Get(), &frame_end, sizeof(frame_end));
  if (result == S_OK) {
    result = get(frame->disjoint.Get(), &disjoint, sizeof(disjoint));
  }
  if (result == S_OK) {
    result = get(frame->frame_begin.Get(), &frame_begin, sizeof(frame_begin));
  }
  if (result == S_FALSE) return false;
  if (FAILED(result)) {
    frame->pending = false;
    ++state.window.rejected_frames;
    return true;
  }
  if (disjoint.Frequency == 0u || frame_end <= frame_begin) {
    frame->pending = false;
    ++state.window.rejected_frames;
    return true;
  }
  const double frame_ms = Ms(frame_end - frame_begin, disjoint.Frequency);
  std::array<double, ID_COUNT> gpu_ms = {};
  std::array<uint32_t, ID_COUNT> scopes = {};
  for (const auto& interval : frame->intervals) {
    if (!interval.ended) continue;
    uint64_t begin = 0u;
    uint64_t end = 0u;
    HRESULT interval_result = get(frame->timestamps[interval.first_query].Get(), &begin, sizeof(begin));
    if (interval_result == S_OK) {
      interval_result = get(frame->timestamps[interval.first_query + 1u].Get(), &end, sizeof(end));
    }
    if (interval_result == S_FALSE) return false;
    if (interval_result != S_OK || end < begin) continue;
    const double interval_ms = Ms(end - begin, disjoint.Frequency);
    if (interval_ms > frame_ms) continue;  // a jump of the counter inside the pass (disjoint frames)
    gpu_ms[interval.id] += interval_ms;
    ++scopes[interval.id];
  }
  frame->pending = false;
  if (frame_ms > 1000.) {  // a clock jump, not a frame
    ++state.window.rejected_frames;
    return true;
  }

  auto add = [&](Window* window) {
    for (uint32_t id = 0u; id < ID_COUNT; ++id) {
      window->gpu_sum_ms[id] += gpu_ms[id];
      window->gpu_max_ms[id] = std::max(window->gpu_max_ms[id], gpu_ms[id]);
      window->cpu_sum_ms[id] += frame->cpu_ms[id];
      window->scopes[id] += scopes[id];
    }
    window->frame_sum_ms += frame_ms;
    window->frame_max_ms = std::max(window->frame_max_ms, frame_ms);
    ++window->frames;
    if (disjoint.Disjoint) {
      ++window->disjoint_frames;
    }
  };
  add(&state.window);
  if (frame->recording_id != 0u && frame->recording_id == state.recording_id && state.csv.is_open()) {
    add(&state.recorded);
    state.csv << std::chrono::duration<double>(frame->start - state.recording_start).count() << ',' << frame_ms << ','
              << (disjoint.Disjoint ? 1 : 0);
    for (const double ms : gpu_ms) {
      state.csv << ',' << ms;
    }
    state.csv << '\n';
  }
  return true;
}

// Keeps the last recording's results (the CSV on disk has its frames).
inline void Reset() {
  State fresh;
  fresh.csv_path = std::move(state.csv_path);
  fresh.recorded = state.recorded;
  fresh.last_recording_id = state.last_recording_id;
  fresh.has_recording = state.has_recording;
  fresh.recording_interrupted = state.recording_interrupted || state.csv.is_open();
  state.csv.close();
  state = std::move(fresh);
}

inline void OnPresent(reshade::api::command_queue* queue, reshade::api::swapchain* swapchain, const reshade::api::rect*,
                      const reshade::api::rect*, uint32_t, const reshade::api::rect*) {
  void* const hwnd = page_hwnd.load();
  if (hwnd == nullptr) return;  // the page was never drawn
  if (swapchain == nullptr || swapchain->get_hwnd() != hwnd) {
    other_presents.fetch_add(1u, std::memory_order_relaxed);  // another window (Dalamud's, overlays)
    return;
  }
  auto* device = queue->get_device();
  auto* cmd_list = queue->get_immediate_command_list();
  if (device->get_api() != reshade::api::device_api::d3d11 || cmd_list == nullptr) return;
  auto* native_device = reinterpret_cast<ID3D11Device*>(device->get_native());
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  if (native_device != state.device || context != state.context) {
    if (state.device != nullptr) {
      Reset();  // the window's device changed (recreated): the old queries belong to the old one
    }
    state.device = native_device;
    state.context = context;
  }
  ++state.presents;

  // End the frame that was measured; a draw whose on_drawn never came stays open and is dropped.
  CloseSpan(context);
  state.pending_draw = -1;
  Frame& frame = state.frames[state.current];
  if (frame.recording) {
    context->End(frame.frame_end.Get());
    context->End(frame.disjoint.Get());
    frame.cpu_ms = state.cpu_frame_ms;
    frame.ended_present = state.presents;
    frame.recording = false;
    frame.pending = true;
  }
  state.cpu_frame_ms = {};

  // Read back the frames the GPU finished, oldest first; stop at the first that isn't done, unless
  // it is overdue for good.
  while (true) {
    Frame* oldest = nullptr;
    for (auto& candidate : state.frames) {
      if (candidate.pending && (oldest == nullptr || candidate.sequence < oldest->sequence)) {
        oldest = &candidate;
      }
    }
    if (oldest == nullptr) break;
    const uint64_t age = state.presents - oldest->ended_present;
    if (Resolve(oldest, age > FRAME_LATENCY)) continue;
    if (age <= DROP_AFTER_PRESENTS) break;
    oldest->pending = false;
    ++state.window.dropped_frames;
  }

  const auto now = std::chrono::steady_clock::now();
  if (std::chrono::duration<double>(now - state.window_start).count() >= DISPLAY_INTERVAL_S) {
    state.window.other_presents = other_presents.exchange(0u, std::memory_order_relaxed);
    if (state.window.frames != 0u) {  // an empty window keeps the last numbers on the page
      state.shown = state.window;
    } else {
      state.shown.skipped_frames = state.window.skipped_frames;
      state.shown.dropped_frames = state.window.dropped_frames;
      state.shown.other_presents = state.window.other_presents;
      state.shown.started_frames = state.window.started_frames;
      state.shown.rejected_frames = state.window.rejected_frames;
    }
    state.window = {};
    state.window_start = now;
  }

  // Next frame: measured while the page is open (it is drawn every frame then) or while recording.
  const uint64_t viewed = last_page_view_ms.load();
  const bool was_measuring = state.measuring;
  state.measuring = (viewed != 0u && GetTickCount64() - viewed < 1000u) || state.csv.is_open();
  if (state.measuring && !was_measuring) {
    state.shown = {};  // reopened: no numbers from before the pause (another zone)
    state.window = {};
    state.window_start = now;
  }
  state.current = (state.current + 1u) % state.frames.size();
  Frame& next = state.frames[state.current];
  if (!state.measuring) return;
  if (next.pending) {  // the GPU is more than FRAME_LATENCY frames behind
    ++state.window.skipped_frames;
    return;
  }
  if (next.disjoint == nullptr) {
    const D3D11_QUERY_DESC disjoint_desc = {.Query = D3D11_QUERY_TIMESTAMP_DISJOINT, .MiscFlags = 0u};
    const D3D11_QUERY_DESC timestamp_desc = {.Query = D3D11_QUERY_TIMESTAMP, .MiscFlags = 0u};
    if (FAILED(state.device->CreateQuery(&disjoint_desc, &next.disjoint))
        || FAILED(state.device->CreateQuery(&timestamp_desc, &next.frame_begin))
        || FAILED(state.device->CreateQuery(&timestamp_desc, &next.frame_end))) {
      next.disjoint.Reset();
      next.frame_begin.Reset();
      next.frame_end.Reset();
      return;
    }
  }
  next.intervals.clear();
  next.used_timestamps = 0u;
  next.sequence = state.next_sequence++;
  next.recording_id = (state.csv.is_open() ? state.recording_id : 0u);
  next.start = now;
  context->Begin(next.disjoint.Get());
  context->End(next.frame_begin.Get());
  next.recording = true;
  next.flushed = false;
  ++state.window.started_frames;
}

inline void OnDestroyDevice(reshade::api::device* device) {
  if (reinterpret_cast<ID3D11Device*>(device->get_native()) == state.device) {
    Reset();
  }
}

inline void StartRecording() {
  if (state.csv.is_open()) return;
  std::array<wchar_t, MAX_PATH> module_path = {};
  const DWORD length = GetModuleFileNameW(addon_module, module_path.data(), static_cast<DWORD>(module_path.size()));
  if (length == 0u || length >= module_path.size()) return;
  const std::time_t now = std::time(nullptr);
  std::tm local = {};
  localtime_s(&local, &now);
  std::array<wchar_t, 32> stamp = {};
  std::wcsftime(stamp.data(), stamp.size(), L"%Y-%m-%d_%H-%M-%S", &local);
  const std::filesystem::path module_file(module_path.data());
  state.csv_path = module_file.parent_path() / (module_file.stem().wstring() + L"-performance-" + stamp.data() + L".csv");
  state.csv.open(state.csv_path);
  if (!state.csv.is_open()) return;
  state.csv << "seconds,frame_gpu_ms,disjoint";
  for (const auto& row : ROWS) {
    state.csv << ',' << row.name;
  }
  state.csv << '\n';
  state.recorded = {};
  state.recording_id = ++state.last_recording_id;
  state.recording_start = std::chrono::steady_clock::now();
  state.has_recording = true;
  state.recording_interrupted = false;
}

inline void StopRecording() {
  state.csv.close();
  state.recording_id = 0u;
}

// UTF-8 for ImGui (the narrow path is the ANSI code page and throws outside it).
inline std::string Utf8(const std::filesystem::path& path) {
  const std::u8string text = path.u8string();
  return {text.begin(), text.end()};
}

}  // namespace internal

// A mod pass: GPU and CPU time from construction to destruction, only when active (the feature
// runs this frame; inactive rows show "off").
struct Scope {
  ID3D11DeviceContext* context;
  Id id;
  int interval;
  std::chrono::steady_clock::time_point cpu_start;

  Scope(reshade::api::command_list* cmd_list, Id scope_id, bool active = true)
      : context(reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native())),
        id(scope_id),
        interval(active ? internal::Begin(context, scope_id) : -1),
        cpu_start(interval >= 0 ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{}) {}
  Scope(const Scope&) = delete;
  Scope& operator=(const Scope&) = delete;
  ~Scope() {
    if (interval < 0) return;
    internal::End(context, interval);
    internal::state.cpu_frame_ms[id] += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - cpu_start).count();
  }
};

// A game draw, timed from its on_draw (after the existing callback, which may run mod passes with
// their own Scope) to its on_drawn (before the existing callback). An on_drawn makes the shader
// module replay the draw, so only for a few fullscreen draws.
template <typename CustomShader>
void TimeDraws(CustomShader* shader, Id id) {
  // Only the immediate context touches the shared state (deferred ones aren't measured).
  shader->on_draw = [id, on_draw = std::move(shader->on_draw)](reshade::api::command_list* cmd_list) {
    if (on_draw && !on_draw(cmd_list)) return false;
    auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
    if (context == internal::state.context) {
      internal::state.pending_draw = internal::Begin(context, id);
    }
    return true;
  };
  shader->on_drawn = [on_drawn = std::move(shader->on_drawn)](reshade::api::command_list* cmd_list) {
    auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
    if (context == internal::state.context) {
      internal::End(context, internal::state.pending_draw);
      internal::state.pending_draw = -1;
    }
    if (on_drawn) {
      on_drawn(cmd_list);
    }
  };
}

// Many small draws (lights): on_draw only (no replay). The first one opens a span, the next
// measured point (another span, scope, timed draw or the present) closes it.
template <typename CustomShader>
void TimeSpans(CustomShader* shader, Id id) {
  shader->on_draw = [id, on_draw = std::move(shader->on_draw)](reshade::api::command_list* cmd_list) {
    if (on_draw && !on_draw(cmd_list)) return false;
    auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
    if (context == internal::state.context && (internal::state.span < 0 || internal::state.span_id != id)) {
      internal::state.span = internal::Begin(context, id);
      internal::state.span_id = id;
    }
    return true;
  };
}

// The page: one row per pass, averaged over DISPLAY_INTERVAL_S.
inline void Draw(reshade::api::effect_runtime* runtime) {
  using internal::state;
  internal::last_page_view_ms = GetTickCount64();
  if (runtime != nullptr) {
    internal::page_hwnd = runtime->get_hwnd();
  }
  const auto& shown = state.shown;

  auto draw_table = [](const char* table_id, const internal::Window& window, uint32_t first, uint32_t last) {
    if (!ImGui::BeginTable(table_id, 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_NoSavedSettings)) return;
    // The numbers keep their width, the names get the rest (and wrap). A narrow menu has no CPU
    // column (measured as if the page had its scrollbar: the column can decide whether it needs one).
    const float number_width = ImGui::CalcTextSize("00.000").x;
    const bool is_narrow = ImGui::GetWindowWidth() - ImGui::GetStyle().ScrollbarSize < number_width * 8.f;
    ImGui::TableSetupColumn("Pass", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("GPU ms", ImGuiTableColumnFlags_WidthFixed, number_width);
    ImGui::TableSetupColumn("Max", ImGuiTableColumnFlags_WidthFixed, number_width);
    ImGui::TableSetupColumn("Share", ImGuiTableColumnFlags_WidthFixed, number_width * 1.3f);
    ImGui::TableSetupColumn("CPU ms",
                            ImGuiTableColumnFlags_WidthFixed
                                | (is_narrow ? ImGuiTableColumnFlags_Disabled : ImGuiTableColumnFlags_None),
                            number_width);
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
      if (window.cpu_sum_ms[id] > 0.) {
        ImGui::Text("%.3f", window.cpu_sum_ms[id] / window_frames);
      } else {
        ImGui::TextDisabled("-");
      }
    }
    ImGui::EndTable();
  };

  if (state.device == nullptr || shown.frames == 0u) {
    ImGui::TextWrapped("Measuring... (starts when this page is open)");
    // For a report if it stays here: per 0.5 s.
    if (state.device == nullptr) {
      ImGui::TextDisabled("No present of this window seen yet (%u presents of other windows).",
                          internal::other_presents.load(std::memory_order_relaxed));
    } else {
      ImGui::TextDisabled("Per 0.5 s: %u started, %u skipped (GPU behind), %u given up, %u unusable, %u presents of other windows.",
                          shown.started_frames, shown.skipped_frames, shown.dropped_frames, shown.rejected_frames,
                          shown.other_presents);
    }
  } else {
    const double frames = static_cast<double>(shown.frames);
    const double frame_ms = shown.frame_sum_ms / frames;
    double mod_ms = 0.;
    for (uint32_t id = 0u; id < FIRST_GAME_PASS; ++id) {
      mod_ms += shown.gpu_sum_ms[id] / frames;
    }
    ImGui::Text("GPU frame: %.2f ms (%.0f fps on the GPU)", frame_ms, (frame_ms > 0. ? 1000. / frame_ms : 0.));
    ImGui::Text("Mod passes: %.2f ms (%.1f %%)", mod_ms, (frame_ms > 0. ? mod_ms * 100. / frame_ms : 0.));
    if (ImGui::IsItemHovered()) {
      ImGui::SetTooltip("Only the mod's own passes. The game passes below include what the game would draw anyway.");
    }
    ImGui::SeparatorText("Mod Passes");
    draw_table("mod_passes", shown, 0u, FIRST_GAME_PASS);
    ImGui::SeparatorText("Game Passes");
    ImGui::TextDisabled("Include the game's own cost: compare with the feature off.");
    draw_table("game_passes", shown, FIRST_GAME_PASS, ID_COUNT);
    ImGui::TextDisabled("%u frames per %.1f s%s%s", shown.frames, DISPLAY_INTERVAL_S,
                        (shown.disjoint_frames != 0u ? ", some while the GPU changed its clock (less exact)" : ""),
                        ((shown.skipped_frames != 0u || shown.dropped_frames != 0u) ? ", some skipped (the GPU was far behind)" : ""));
  }

  ImGui::SeparatorText("Recording");
  ImGui::TextWrapped("Writes every measured frame to a CSV file next to the add-on, also with the menu closed (e.g. for a benchmark run).");
  if (state.csv.is_open()) {
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - state.recording_start).count();
    std::array<char, 96> label = {};
    // The ID after ### stays the same while the text counts up (else no click would land).
    std::snprintf(label.data(), label.size(), "Stop recording (%.0f s, %u frames)###StopRecording", seconds, state.recorded.frames);
    if (ImGui::Button(label.data())) {
      internal::StopRecording();
    }
  } else if (ImGui::Button("Start recording")) {
    internal::StartRecording();
  }
  if (state.has_recording && !state.csv.is_open()) {
    if (state.recording_interrupted) {
      ImGui::TextWrapped("Recording stopped: the game recreated its device.");
    }
    if (state.recorded.frames == 0u) {
      ImGui::TextDisabled("No frames recorded.");
    } else {
      const std::string path = internal::Utf8(state.csv_path);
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
