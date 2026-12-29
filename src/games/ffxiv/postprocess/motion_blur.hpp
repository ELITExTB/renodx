/*
 * Camera / object split for the motion blur (motion_blur.hlsli in the tone map).
 *
 * The game's velocity pass 0x4C699FFE (compute, full res) writes the velocity buffer the motion
 * blur, the AO temporal pass and the upscalers read: per pixel the object velocity from G-buffer 4
 * (moving objects: characters, mounts, NPCs) or, for static pixels and the sky, the camera's
 * reprojection (m_ProjToProjPrevMatrix + m_JitterVelocity). Right after it, while its constants and
 * depth are still bound, motion_blur_camera writes the camera's reprojection for every pixel into
 * the mod's own texture (the game's buffer is untouched). The blur then sorts each pixel: moving
 * like the static world (velocity == camera) gets Camera Motion Blur, moving on its own gets
 * Object Motion Blur, both along the pixel's real screen motion (see motion_blur.hlsli).
 */

#pragma once

#include <Windows.h>

#include <cstdint>

#include <include/reshade.hpp>

#include <embed/shaders.h>

#include "../../../utils/state.hpp"
#include "../ao/ao_full.hpp"
#include "../core/compute_backup.hpp"
#include "../shared.h"

namespace motion_blur {

struct State {
  reshade::api::device* device = nullptr;  // the first D3D11 device (as ao_full)
  reshade::api::pipeline camera_pass = {0u};
  ao_full::Texture camera_velocity;
  uint32_t width = 0u;
  uint32_t height = 0u;
  bool ready = false;  // written this frame
};

inline State state;
inline ShaderInjectData* injection = nullptr;

inline bool Enabled() {
  return injection != nullptr && injection->custom_motion_blur != 0.f;
}

// The camera velocity of this frame for the tone map (unbound: the blur uses the full velocity).
inline reshade::api::resource_view CameraVelocityView() {
  if (!state.ready) return {0u};
  return state.camera_velocity.srv;
}

// The game's velocity and hardware depth, bound by its AO temporal pass 0x595895C7 (compute t0,
// t3), pushed to the tone map at t20/t21. Captured again each frame (before the tone map); without
// it (game AO off, some cutscenes) the old views would stay, the game may reuse those textures:
// dropped at present.
struct Inputs {
  reshade::api::resource_view velocity = {0u};
  reshade::api::resource_view depth = {0u};
};
inline Inputs inputs;

inline bool OnAoTemporalDraw(reshade::api::command_list* cmd_list) {
  inputs.velocity = renodx::utils::state::GetBoundResourceView(
      cmd_list, reshade::api::shader_stage::compute, reshade::api::descriptor_type::shader_resource_view, 0u);
  inputs.depth = renodx::utils::state::GetBoundResourceView(
      cmd_list, reshade::api::shader_stage::compute, reshade::api::descriptor_type::shader_resource_view, 3u);
  return true;
}

// Before the tone map: velocity, depth and the camera velocity at t20-t22.
inline void OnToneMapDraw(reshade::api::command_list* cmd_list) {
  if (!Enabled()) return;
  // Always bind all slots: without captured inputs they are cleared (the shader then skips the
  // blur, or the camera / object split), otherwise the point lights' G-buffers could still be
  // bound at t20/t21.
  const bool ready = inputs.velocity.handle != 0u && inputs.depth.handle != 0u;
  reshade::api::resource_view views[3] = {ready ? inputs.velocity : reshade::api::resource_view{0u},
                                          ready ? inputs.depth : reshade::api::resource_view{0u},
                                          CameraVelocityView()};
  cmd_list->push_descriptors(
      reshade::api::shader_stage::pixel, reshade::api::pipeline_layout{0u}, 0,
      reshade::api::descriptor_table_update{{}, 20, 0, 3, reshade::api::descriptor_type::texture_shader_resource_view, views});
}

// Behind the tone map: the camera velocity is written as a compute UAV next frame.
inline void OnToneMapDrawn(reshade::api::command_list* cmd_list) {
  if (CameraVelocityView().handle == 0u) return;
  reshade::api::resource_view view = {0u};
  cmd_list->push_descriptors(
      reshade::api::shader_stage::pixel, reshade::api::pipeline_layout{0u}, 0,
      reshade::api::descriptor_table_update{{}, 22, 0, 1, reshade::api::descriptor_type::texture_shader_resource_view, &view});
}

// Behind the game's velocity pass 0x4C699FFE: its u0 is the velocity buffer (sizes the texture).
inline void OnVelocityPassDrawn(reshade::api::command_list* cmd_list) {
  if (!Enabled() || cmd_list->get_device() != state.device || state.camera_pass.handle == 0u) return;
  if (ao_full::state.constants_layout.handle == 0u) return;
  auto game_velocity = renodx::utils::state::GetBoundResourceView(
      cmd_list, reshade::api::shader_stage::compute, reshade::api::descriptor_type::unordered_access_view, 0u);
  if (game_velocity.handle == 0u) return;
  auto* device = cmd_list->get_device();
  const auto desc = device->get_resource_desc(device->get_resource_from_view(game_velocity));
  if (desc.texture.width != state.width || desc.texture.height != state.height
      || state.camera_velocity.resource.handle == 0u) {
    ao_full::DestroyTexture(device, state.camera_velocity);
    state.width = 0u;
    state.height = 0u;
    if (!ao_full::CreateTexture(device, desc.texture.width, desc.texture.height, reshade::api::format::r16g16_float,
                                state.camera_velocity)) {
      return;
    }
    state.width = desc.texture.width;
    state.height = desc.texture.height;
  }

  const ComputeBackup compute_backup(cmd_list);  // the game's bindings back at the end
  ao_full::PushUavs(cmd_list, 0, {state.camera_velocity.uav});
  ao_full::Dispatch(cmd_list, state.camera_pass, state.width, state.height);
  state.ready = true;
}

inline void OnInitDevice(reshade::api::device* device) {
  if (device->get_api() != reshade::api::device_api::d3d11 || state.device != nullptr) return;
  state.device = device;
  state.camera_pass = ao_full::CreateComputePipeline(device, __motion_blur_camera);
}

inline void OnDestroyDevice(reshade::api::device* device) {
  if (device != state.device) return;
  ao_full::DestroyTexture(device, state.camera_velocity);
  if (state.camera_pass.handle != 0u) device->destroy_pipeline(state.camera_pass);
  state = {};
}

inline void OnDestroyResourceView(reshade::api::device*, reshade::api::resource_view view) {
  if (view.handle == inputs.velocity.handle) inputs.velocity = {0u};
  if (view.handle == inputs.depth.handle) inputs.depth = {0u};
}

inline void OnPresent(reshade::api::command_queue*, reshade::api::swapchain*, const reshade::api::rect*,
                      const reshade::api::rect*, uint32_t, const reshade::api::rect*) {
  state.ready = false;
  inputs = {};
}

inline void Use(DWORD fdw_reason, ShaderInjectData* data) {
  switch (fdw_reason) {
    case DLL_PROCESS_ATTACH:
      injection = data;
      reshade::register_event<reshade::addon_event::init_device>(OnInitDevice);
      reshade::register_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      reshade::register_event<reshade::addon_event::present>(OnPresent);
      reshade::register_event<reshade::addon_event::destroy_resource_view>(OnDestroyResourceView);
      break;
    case DLL_PROCESS_DETACH:
      reshade::unregister_event<reshade::addon_event::init_device>(OnInitDevice);
      reshade::unregister_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      reshade::unregister_event<reshade::addon_event::present>(OnPresent);
      reshade::unregister_event<reshade::addon_event::destroy_resource_view>(OnDestroyResourceView);
      break;
  }
}

}  // namespace motion_blur
