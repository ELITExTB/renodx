/*
 * Passes on the game's image behind the first scene draw into the back buffer, once per frame (after
 * DLSS / FSR, before the UI): the scene copy (0x6CFFD968 behind DLSS, 0xB0CE42B9 without; both are
 * used elsewhere in the frame too, the back buffer check picks the copy), else the vignette
 * composite 0x712EB335 on top of it (the game skips it with its vignette option off). Frames without
 * them (loading screens) get neither, ReShade then renders at present as usual.
 * - Sharpening (RCAS) and film grain (scene_finish.ps_5_0.hlsl): after the upscaler, which would
 *   otherwise accumulate the grain over frames (DLSS) or scale it (FSR1).
 * - ReShade Before UI: until the final pass the game's image (the back buffer with scRGB output, its
 *   FP16 clone with HDR10) is 2.2 encoded with 1 = UI white; the effects expect the swap chain's
 *   encoding (scRGB, or PQ with HDR10 output). The image is copied (scratch) and decoded
 *   (reshade_before_ui_*.ps_5_0.hlsl) into the swap chain's current back buffer, the effects run
 *   on that, and it is copied (effects_copy) and encoded back into the game's image. The decode pass
 *   sharpens, the encode pass adds the film grain. The final pass overwrites the back buffer at present anyway. The effects must render on
 *   the back buffer itself: for any other render target ReShade compiles a permutation with an
 *   unknown color space, which fails for effects whose uniforms or techniques depend on it (Lilium's
 *   HDR shaders). If the passes can't be set up, ReShade renders at present.
 */

#pragma once

#include <Windows.h>
#include <d3d11_1.h>

#include <cstdint>
#include <shared_mutex>
#include <span>
#include <vector>

#include <include/reshade.hpp>

#include <embed/shaders.h>

#include "../../../utils/data.hpp"
#include "../../../utils/render.hpp"
#include "../../../utils/resource.hpp"
#include "../../../utils/swapchain.hpp"
#include "../core/d3d11_state_backup.hpp"
#include "../shared.h"

namespace scene_finish {

inline ShaderInjectData* injection = nullptr;

inline float render_reshade_before_ui = 0.f;  // setting "ReShade Before UI"
inline bool done_this_frame = false;

struct State {
  reshade::api::device* device = nullptr;  // the device the passes were set up on
  reshade::api::resource scratch = {0u};  // copy of the game's image, read by the decode / finish pass
  reshade::api::resource_view scratch_srv = {0u};
  reshade::api::resource_view target = {0u};  // the game's image view the passes were set up for
  renodx::utils::render::RenderPass finish;  // sharpening + film grain without ReShade Before UI
  // ReShade Before UI, set up on first use:
  reshade::api::resource effects_copy = {0u};  // copy of the back buffer after the effects (scratch if same format)
  reshade::api::resource_view effects_copy_srv = {0u};
  reshade::api::resource back_buffer = {0u};
  reshade::api::resource_view back_buffer_rtv = {0u};
  renodx::utils::render::RenderPass decode;
  renodx::utils::render::RenderPass encode;
};
inline State state;

// ReShade Before UI's part only (the finish pass and the scratch copy stay).
inline void DestroyReShadePasses(reshade::api::device* device) {
  auto& passes = state;
  passes.decode.DestroyAll(device);
  passes.encode.DestroyAll(device);
  if (passes.effects_copy.handle != passes.scratch.handle) {
    if (passes.effects_copy_srv.handle != 0u) device->destroy_resource_view(passes.effects_copy_srv);
    if (passes.effects_copy.handle != 0u) device->destroy_resource(passes.effects_copy);
  }
  if (passes.back_buffer_rtv.handle != 0u) device->destroy_resource_view(passes.back_buffer_rtv);
  passes.effects_copy = {0u};
  passes.effects_copy_srv = {0u};
  passes.back_buffer = {0u};
  passes.back_buffer_rtv = {0u};
  passes.decode = {};
  passes.encode = {};
}

// Only for the device the passes were set up on (another swap chain or device going away, e.g. an
// overlay's, leaves them alone).
inline void DestroyPasses(reshade::api::device* device) {
  auto& passes = state;
  if (passes.device != nullptr && device != passes.device) return;
  DestroyReShadePasses(device);
  passes.finish.DestroyAll(device);
  if (passes.scratch_srv.handle != 0u) device->destroy_resource_view(passes.scratch_srv);
  if (passes.scratch.handle != 0u) device->destroy_resource(passes.scratch);
  passes = {};
}

// Full screen pass on the game's image size, with the shader data at b13.
inline void SetupPass(renodx::utils::render::RenderPass* pass, reshade::api::resource_view rtv, reshade::api::resource_view srv,
                    reshade::api::format format, std::span<const uint8_t> pixel_shader, const reshade::api::resource_desc& desc) {
  pass->render_target_slots.views = {rtv};
  pass->shader_resource_slots.views = {srv};
  pass->pipeline_subobjects.vertex_shader = __final_vertex_shader;
  pass->pipeline_subobjects.pixel_shader = pixel_shader;
  pass->pipeline_subobjects.render_target_formats = {format};
  pass->auto_generate_render_target_formats = false;
  pass->auto_generate_viewport = false;
  pass->viewports = {{
      .x = 0.f,
      .y = 0.f,
      .width = static_cast<float>(desc.texture.width),
      .height = static_cast<float>(desc.texture.height),
      .min_depth = 0.f,
      .max_depth = 1.f,
  }};
  pass->push_constants = {{{.slot = 13, .space = 0},
                           std::span<const float>(reinterpret_cast<const float*>(injection),
                                                  sizeof(ShaderInjectData) / sizeof(float))}};
}

// The decode / encode passes and the back buffer view for ReShade Before UI. False if they can't be
// set up (ReShade then renders at present).
inline bool SetupReShadePasses(reshade::api::device* device, reshade::api::resource back_buffer, reshade::api::resource_view rtv,
                        const reshade::api::resource_desc& image_desc) {
  auto& passes = state;
  const auto back_buffer_desc = device->get_resource_desc(back_buffer);
  if (back_buffer_desc.texture.width != image_desc.texture.width
      || back_buffer_desc.texture.height != image_desc.texture.height) {
    return false;
  }
  const auto shader_resource = reshade::api::resource_usage::shader_resource;
  const auto image_format = reshade::api::format_to_default_typed(image_desc.texture.format);
  const auto back_buffer_format = reshade::api::format_to_default_typed(back_buffer_desc.texture.format);
  if (!device->create_resource_view(
          back_buffer, reshade::api::resource_usage::render_target,
          reshade::api::resource_view_desc(reshade::api::resource_view_type::texture_2d, back_buffer_format, 0, 1, 0, 1),
          &passes.back_buffer_rtv)) {
    return false;
  }
  passes.back_buffer = back_buffer;
  if (back_buffer_format == image_format) {
    passes.effects_copy = passes.scratch;
    passes.effects_copy_srv = passes.scratch_srv;
  } else if (!device->create_resource(
                 reshade::api::resource_desc(image_desc.texture.width, image_desc.texture.height, 1, 1,
                                             back_buffer_desc.texture.format, 1, reshade::api::memory_heap::gpu_only,
                                             shader_resource | reshade::api::resource_usage::copy_dest),
                 nullptr, shader_resource, &passes.effects_copy)
             || !device->create_resource_view(passes.effects_copy, shader_resource,
                                              reshade::api::resource_view_desc(back_buffer_format), &passes.effects_copy_srv)) {
    return false;
  }
  SetupPass(&passes.decode, passes.back_buffer_rtv, passes.scratch_srv, back_buffer_format, __reshade_before_ui_decode, image_desc);
  SetupPass(&passes.encode, rtv, passes.effects_copy_srv, image_format, __reshade_before_ui_encode, image_desc);
  return true;
}


inline void OnSceneToBackBufferDrawn(reshade::api::command_list* cmd_list) {
  const bool finish = injection->custom_film_grain != 0.f || injection->custom_sharpening > 0.f;
  if ((!finish && render_reshade_before_ui == 0.f) || done_this_frame
      || !renodx::utils::swapchain::HasBackBufferRenderTarget(cmd_list)) {
    return;
  }
  auto* cmd_list_data = renodx::utils::data::Get<renodx::utils::swapchain::CommandListData>(cmd_list);
  if (cmd_list_data == nullptr || cmd_list_data->current_render_targets.empty()) return;
  auto rtv = cmd_list_data->current_render_targets[0];
  if (rtv.handle == 0u) return;
  // With HDR10 output the back buffer is cloned to FP16; the game's image is the clone.
  renodx::utils::resource::GetResourceViewInfo(rtv, [&rtv](const auto& info) {
    if (info.clone.handle != 0u) {
      rtv = info.clone;
    }
  });
  auto* device = cmd_list->get_device();
  auto* data = renodx::utils::data::Get<renodx::utils::swapchain::DeviceData>(device);
  if (data == nullptr) return;
  // Not under the lock while rendering: render_effects runs ReShade's effect events.
  std::vector<reshade::api::effect_runtime*> runtimes;
  if (render_reshade_before_ui != 0.f) {
    const std::shared_lock lock(data->mutex);
    runtimes.assign(data->effect_runtimes.begin(), data->effect_runtimes.end());
  }

  auto& passes = state;
  const auto image = device->get_resource_from_view(rtv);
  const auto image_desc = device->get_resource_desc(image);
  const auto back_buffer = runtimes.empty() ? reshade::api::resource{0u} : runtimes.front()->get_current_back_buffer();
  if (passes.scratch.handle != 0u) {
    const auto scratch_desc = device->get_resource_desc(passes.scratch);
    if (passes.target.handle != rtv.handle
        || (passes.back_buffer.handle != 0u && back_buffer.handle != 0u && passes.back_buffer.handle != back_buffer.handle)
        || scratch_desc.texture.width != image_desc.texture.width
        || scratch_desc.texture.height != image_desc.texture.height
        || scratch_desc.texture.format != image_desc.texture.format) {
      DestroyPasses(device);
    }
  }
  if (passes.scratch.handle == 0u) {
    const auto shader_resource = reshade::api::resource_usage::shader_resource;
    const auto image_format = reshade::api::format_to_default_typed(image_desc.texture.format);
    if (!device->create_resource(
            reshade::api::resource_desc(image_desc.texture.width, image_desc.texture.height, 1, 1,
                                        image_desc.texture.format, 1, reshade::api::memory_heap::gpu_only,
                                        shader_resource | reshade::api::resource_usage::copy_dest),
            nullptr, shader_resource, &passes.scratch)
        || !device->create_resource_view(passes.scratch, shader_resource,
                                         reshade::api::resource_view_desc(image_format), &passes.scratch_srv)) {
      DestroyPasses(device);
      return;
    }
    passes.device = device;
    passes.target = rtv;
    SetupPass(&passes.finish, rtv, passes.scratch_srv, image_format, __scene_finish, image_desc);
  }
  // Without ReShade Before UI's passes (back buffer of another size, a mode switch) sharpening and
  // film grain still run; ReShade then renders at present.
  bool effects = back_buffer.handle != 0u;
  if (effects && passes.back_buffer_rtv.handle == 0u && !SetupReShadePasses(device, back_buffer, rtv, image_desc)) {
    DestroyReShadePasses(device);
    effects = false;
  }

  const D3D11StateBackup state_backup(reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native()));
  cmd_list->copy_resource(image, passes.scratch);
  if (effects && passes.decode.Render(cmd_list)) {
    done_this_frame = true;
    for (auto* runtime : runtimes) {
      runtime->render_effects(cmd_list, passes.back_buffer_rtv, passes.back_buffer_rtv);
    }
    cmd_list->copy_resource(back_buffer, passes.effects_copy);
    passes.encode.Render(cmd_list);
  } else if (finish && passes.finish.Render(cmd_list)) {
    done_this_frame = true;
  }
}

inline void OnPresent(reshade::api::command_queue*, reshade::api::swapchain*, const reshade::api::rect*,
                      const reshade::api::rect*, uint32_t, const reshade::api::rect*) {
  done_this_frame = false;
}

// Before the swap chain's buffers are resized or released: ReShade Before UI's view of the back
// buffer holds a reference, with it ResizeBuffers fails (DXGI_ERROR_INVALID_CALL) and the game keeps
// the old size (fullscreen 2560x1440 on a 3440x1440 buffer: the image shifted left, the rest smeared).
// Set up again at the next scene copy.
inline void OnDestroySwapchain(reshade::api::swapchain* swapchain, bool) {
  DestroyPasses(swapchain->get_device());
}

inline void Use(DWORD fdw_reason, ShaderInjectData* data) {
  switch (fdw_reason) {
    case DLL_PROCESS_ATTACH:
      injection = data;
      reshade::register_event<reshade::addon_event::destroy_device>(DestroyPasses);
      reshade::register_event<reshade::addon_event::destroy_swapchain>(OnDestroySwapchain);
      reshade::register_event<reshade::addon_event::present>(OnPresent);
      break;
    case DLL_PROCESS_DETACH:
      reshade::unregister_event<reshade::addon_event::destroy_device>(DestroyPasses);
      reshade::unregister_event<reshade::addon_event::destroy_swapchain>(OnDestroySwapchain);
      reshade::unregister_event<reshade::addon_event::present>(OnPresent);
      break;
  }
}

}  // namespace scene_finish
