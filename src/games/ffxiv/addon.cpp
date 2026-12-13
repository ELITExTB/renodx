/*
 * Copyright (C) 2024 Ersh
 * SPDX-License-Identifier: MIT
 */

#define ImTextureID ImU64

#define DEBUG_LEVEL_0

#include <d3d11_1.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <shared_mutex>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <deps/imgui/imgui.h>
#include <include/reshade.hpp>

#include <embed/shaders.h>

#include "../../mods/shader.hpp"
#include "../../mods/swapchain.hpp"
#include "../../utils/platform.hpp"
#include "../../utils/random.hpp"
#include "../../utils/render.hpp"
#include "../../utils/settings.hpp"
#include "../../utils/state.hpp"
#include "../../utils/swapchain.hpp"
#include "./shared.h"

namespace {

ShaderInjectData shader_injection;

}  // namespace

#include "./ao_full.hpp"
#include "./ao_masks.hpp"
#include "./bloom.hpp"
#include "./composite.hpp"
#include "./fog.hpp"
#include "./gi.hpp"
#include "./motion_blur.hpp"
#include "./scene_capture.hpp"
#include "./previous_positions.hpp"
#include "./scene_color.hpp"
#include "./ssr.hpp"
#include "./irises.hpp"
#include "./menu.hpp"
#include "./point_lights.hpp"
#include "./pupils.hpp"
#include "./sky_occlusion.hpp"

namespace {

// AO debug view: the game's AO texture (u5 of the main pass; after its two denoise passes it
// holds the final, spatially denoised AO) shown in place of the image in the grading pass.
struct AoDebugView {
  reshade::api::resource resource = {0u};
  reshade::api::resource_view srv = {0u};
} ao_debug;

void ReleaseAoDebugView(reshade::api::device* device) {
  if (ao_debug.srv.handle != 0u) device->destroy_resource_view(ao_debug.srv);
  ao_debug = {};
}

void CaptureAoTexture(reshade::api::command_list* cmd_list) {
  auto uav = renodx::utils::state::GetBoundResourceView(
      cmd_list, reshade::api::shader_stage::compute, reshade::api::descriptor_type::unordered_access_view, 5u);
  if (uav.handle == 0u) return;
  auto* device = cmd_list->get_device();
  auto resource = device->get_resource_from_view(uav);
  if (resource.handle == 0u) return;
  if (resource.handle == ao_debug.resource.handle && ao_debug.srv.handle != 0u) return;

  ReleaseAoDebugView(device);
  auto desc = device->get_resource_desc(resource);
  reshade::api::resource_view srv = {0u};
  if (device->create_resource_view(
          resource, reshade::api::resource_usage::shader_resource,
          reshade::api::resource_view_desc(reshade::api::format_to_default_typed(desc.texture.format)), &srv)) {
    ao_debug.resource = resource;
    ao_debug.srv = srv;
  }
}

// Debug views of the tone map pass: AO at t10, GI at t11.
void PushDebugView(reshade::api::command_list* cmd_list, uint32_t slot, reshade::api::resource_view view) {
  cmd_list->push_descriptors(
      reshade::api::shader_stage::pixel, reshade::api::pipeline_layout{0u}, 0,
      reshade::api::descriptor_table_update{{}, slot, 0, 1, reshade::api::descriptor_type::texture_shader_resource_view, &view});
}

// Material G-buffers for the light pre-pass lights (not all of them bind them): captured at the
// sun draw, which comes first in the light pre-pass, and pushed to t20/t21. Every sun variant
// captures (the shadowless ones from point_lights::kSuns bind them at t3 or t5); kGBuffer1Slot is
// its G-buffer 1 register (G-buffer 2 follows). Dropped at present: stale views would show whatever the game reuses those
// textures for.
struct LightGBuffers {
  reshade::api::resource_view gbuffer1 = {0u};
  reshade::api::resource_view gbuffer2 = {0u};
} light_gbuffers;

template <uint32_t kGBuffer1Slot>
bool OnSunLightDraw(reshade::api::command_list* cmd_list) {
  light_gbuffers.gbuffer1 = renodx::utils::state::GetBoundResourceView(
      cmd_list, reshade::api::shader_stage::pixel, reshade::api::descriptor_type::shader_resource_view, kGBuffer1Slot);
  light_gbuffers.gbuffer2 = renodx::utils::state::GetBoundResourceView(
      cmd_list, reshade::api::shader_stage::pixel, reshade::api::descriptor_type::shader_resource_view, kGBuffer1Slot + 1u);
  return true;
}

// Also replaced while the sky occlusion is on: the generated lights read the AO without it (.y).
bool OnPointLightReplace(reshade::api::command_list*) {
  return shader_injection.custom_brdf_diffuse != 0.f
         || (shader_injection.custom_sss != 0.f && shader_injection.custom_sss_point_lights != 0.f
             && shader_injection.custom_sss_strength > 0.f)
         || sky_occlusion::Enabled();
}

bool OnPointLightDraw(reshade::api::command_list* cmd_list) {
  if (shader_injection.custom_brdf_diffuse == 0.f) return true;
  // Always bind both slots: without captured G-buffers they are cleared (the shader then stays
  // vanilla), otherwise the bloom pyramid or the motion blur inputs could still be bound there.
  const bool ready = light_gbuffers.gbuffer1.handle != 0u && light_gbuffers.gbuffer2.handle != 0u;
  reshade::api::resource_view views[2] = {ready ? light_gbuffers.gbuffer1 : reshade::api::resource_view{0u},
                                          ready ? light_gbuffers.gbuffer2 : reshade::api::resource_view{0u}};
  cmd_list->push_descriptors(
      reshade::api::shader_stage::pixel, reshade::api::pipeline_layout{0u}, 0,
      reshade::api::descriptor_table_update{{}, 20, 0, 2, reshade::api::descriptor_type::texture_shader_resource_view, views});
  return true;
}

// Motion blur inputs, bound by the game's AO temporal pass 0x595895C7 (compute t0 velocity,
// t3 hardware depth), pushed to the tone map at t20/t21.
struct {
  reshade::api::resource_view velocity = {0u};
  reshade::api::resource_view depth = {0u};
} motion_blur_inputs;

bool OnAoTemporalDraw(reshade::api::command_list* cmd_list) {
  motion_blur_inputs.velocity = renodx::utils::state::GetBoundResourceView(
      cmd_list, reshade::api::shader_stage::compute, reshade::api::descriptor_type::shader_resource_view, 0u);
  motion_blur_inputs.depth = renodx::utils::state::GetBoundResourceView(
      cmd_list, reshade::api::shader_stage::compute, reshade::api::descriptor_type::shader_resource_view, 3u);
  return true;
}

reshade::api::resource_view AoDebugSource() {
  if (ao_full::Active()) return ao_full::ResultView();
  return ao_debug.srv;
}

// AO debug view at t10 of the tone map pass and the grading pass. The tone map always runs, the
// grading pass is skipped in some areas (housing, gpose, some open world zones); where it runs it
// shows the same view again on top of the tone map's.
bool OnAoDebugDraw(reshade::api::command_list* cmd_list) {
  if (shader_injection.custom_ao_debug != 0.f) {
    auto view = AoDebugSource();
    if (view.handle != 0u) PushDebugView(cmd_list, 10u, view);
  }
  return true;
}

void OnAoDebugDrawn(reshade::api::command_list* cmd_list) {
  if (shader_injection.custom_ao_debug != 0.f && AoDebugSource().handle != 0u) {
    PushDebugView(cmd_list, 10u, {0u});
  }
}

// AO and GI debug views, for the tone map and the grading pass.
void OnDebugViewsDrawn(reshade::api::command_list* cmd_list) {
  OnAoDebugDrawn(cmd_list);
  if (shader_injection.custom_gi_debug != 0.f) {
    PushDebugView(cmd_list, 11u, {0u});
  }
}

bool OnDebugViewsDraw(reshade::api::command_list* cmd_list) {
  OnAoDebugDraw(cmd_list);
  if (shader_injection.custom_gi_debug != 0.f) {
    PushDebugView(cmd_list, 11u, gi::DebugView());
  }
  return true;
}

void OnToneMapDrawn(reshade::api::command_list* cmd_list) {
  OnDebugViewsDrawn(cmd_list);
  scene_capture::OnToneMapDrawn(cmd_list);
  // The camera velocity is written as a compute UAV next frame.
  if (motion_blur::CameraVelocityView().handle != 0u) PushDebugView(cmd_list, 22u, {0u});
}

bool OnToneMapDraw(reshade::api::command_list* cmd_list) {
  OnDebugViewsDraw(cmd_list);
  if (shader_injection.custom_motion_blur == 0.f) return true;
  // Always bind all slots: without captured inputs they are cleared (the shader then skips the
  // blur, or the camera / object split), otherwise the point lights' G-buffers could still be
  // bound at t20/t21.
  const bool ready = motion_blur_inputs.velocity.handle != 0u && motion_blur_inputs.depth.handle != 0u;
  reshade::api::resource_view views[3] = {ready ? motion_blur_inputs.velocity : reshade::api::resource_view{0u},
                                          ready ? motion_blur_inputs.depth : reshade::api::resource_view{0u},
                                          motion_blur::CameraVelocityView()};
  cmd_list->push_descriptors(
      reshade::api::shader_stage::pixel, reshade::api::pipeline_layout{0u}, 0,
      reshade::api::descriptor_table_update{{}, 20, 0, 3, reshade::api::descriptor_type::texture_shader_resource_view, views});
  return true;
}

void OnDestroyResourceViewLights(reshade::api::device*, reshade::api::resource_view view) {
  if (view.handle == light_gbuffers.gbuffer1.handle) light_gbuffers.gbuffer1 = {0u};
  if (view.handle == light_gbuffers.gbuffer2.handle) light_gbuffers.gbuffer2 = {0u};
  if (view.handle == motion_blur_inputs.velocity.handle) motion_blur_inputs.velocity = {0u};
  if (view.handle == motion_blur_inputs.depth.handle) motion_blur_inputs.depth = {0u};
}

bool OnAoMainPass(reshade::api::command_list* cmd_list) {
  if (shader_injection.custom_ao_debug != 0.f) CaptureAoTexture(cmd_list);
  // Half res GT-VBAO in the game's pass. With the full res passes active, the game's own result
  // is replaced anyway, so its pass stays vanilla (cheap, and the fallback if full res fails).
  return shader_injection.custom_ao_mode == 1.f && shader_injection.custom_ao_resolution == 0.f;
}

// Behind the game's AO main pass: the sky occlusion (CORTAO's main pass reads its horizons), then
// the full res AO's main and denoise passes (both need the game's AO constants that are still bound).
void OnAoMainPassDrawn(reshade::api::command_list* cmd_list) {
  sky_occlusion::OnAoMainPassDrawn(cmd_list);
  ao_full::OnMainPassDrawn(cmd_list);
}

// Passes on the game's image behind the first scene draw into the back buffer, once per frame (after
// DLSS / FSR, before the UI): the scene copy (0x6CFFD968 behind DLSS, 0xB0CE42B9 without; both are
// used elsewhere in the frame too, the back buffer check picks the copy), else the vignette
// composite 0x712EB335 on top of it (the game skips it with its vignette option off). Frames without
// them (loading screens) get neither, ReShade then renders at present as usual.
// - Sharpening (RCAS) and film grain (scene_finish.ps_5_0.hlsl): after the upscaler, which would
//   otherwise accumulate the grain over frames (DLSS) or scale it (FSR1).
// - ReShade Before UI: until the final pass the game's image (the back buffer with scRGB output, its
//   FP16 clone with HDR10) is 2.2 encoded with 1 = UI white; the effects expect the swap chain's
//   encoding (scRGB, or PQ with HDR10 output). The image is copied (scratch) and decoded
//   (reshade_before_ui_*.ps_5_0.hlsl) into the swap chain's current back buffer, the effects run
//   on that, and it is copied (effects_copy) and encoded back into the game's image. The decode pass
//   sharpens, the encode pass adds the film grain. The final pass overwrites the back buffer at present anyway. The effects must render on
//   the back buffer itself: for any other render target ReShade compiles a permutation with an
//   unknown color space, which fails for effects whose uniforms or techniques depend on it (Lilium's
//   HDR shaders). If the passes can't be set up, ReShade renders at present.
float render_reshade_before_ui = 0.f;
bool scene_passes_done = false;

struct ScenePasses {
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
ScenePasses scene_passes;

void DestroyScenePasses(reshade::api::device* device) {
  auto& passes = scene_passes;
  passes.finish.DestroyAll(device);
  passes.decode.DestroyAll(device);
  passes.encode.DestroyAll(device);
  if (passes.effects_copy.handle == passes.scratch.handle) {
    passes.effects_copy = {0u};
    passes.effects_copy_srv = {0u};
  }
  for (auto view : {passes.scratch_srv, passes.effects_copy_srv, passes.back_buffer_rtv}) {
    if (view.handle != 0u) {
      device->destroy_resource_view(view);
    }
  }
  for (auto resource : {passes.scratch, passes.effects_copy}) {
    if (resource.handle != 0u) {
      device->destroy_resource(resource);
    }
  }
  passes = {};
}

// Full screen pass on the game's image size, with the shader data at b13.
void SetupScenePass(renodx::utils::render::RenderPass* pass, reshade::api::resource_view rtv, reshade::api::resource_view srv,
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
                           std::span<const float>(reinterpret_cast<const float*>(&shader_injection),
                                                  sizeof(shader_injection) / sizeof(float))}};
}

// The decode / encode passes and the back buffer view for ReShade Before UI. False if they can't be
// set up (ReShade then renders at present).
bool SetupReShadePasses(reshade::api::device* device, reshade::api::resource back_buffer, reshade::api::resource_view rtv,
                        const reshade::api::resource_desc& image_desc) {
  auto& passes = scene_passes;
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
  SetupScenePass(&passes.decode, passes.back_buffer_rtv, passes.scratch_srv, back_buffer_format, __reshade_before_ui_decode, image_desc);
  SetupScenePass(&passes.encode, rtv, passes.effects_copy_srv, image_format, __reshade_before_ui_encode, image_desc);
  return true;
}

// Saves the D3D11 pipeline state that the scene passes change and puts it back afterwards, directly
// on the device context. The game caches its bound state and does not rebind what it thinks is
// still bound (the vignette mask after the scene copy inherits the blend state), so anything the
// passes leave behind leaks into the game's later draws. Constant buffers keep their D3D11.1 offsets
// (the 11.0 setters would reset them).
class D3D11StateBackup {
 public:
  explicit D3D11StateBackup(ID3D11DeviceContext* context) : context_(context) {
    if (context_ == nullptr) return;
    context_->IAGetInputLayout(&input_layout_);
    context_->IAGetPrimitiveTopology(&topology_);
    context_->IAGetVertexBuffers(0u, kVertexBuffers, vertex_buffers_.data(), strides_.data(), offsets_.data());
    context_->IAGetIndexBuffer(&index_buffer_, &index_format_, &index_offset_);

    context_->QueryInterface(__uuidof(ID3D11DeviceContext1), reinterpret_cast<void**>(&context1_));
    context_->VSGetShader(&vertex_shader_, vs_instances_.data(), &vs_instance_count_);
    if (context1_ != nullptr) {
      context1_->VSGetConstantBuffers1(0u, kConstantBuffers, vs_constant_buffers_.data(), vs_first_constants_.data(), vs_num_constants_.data());
    } else {
      context_->VSGetConstantBuffers(0u, kConstantBuffers, vs_constant_buffers_.data());
    }
    context_->HSGetShader(&hull_shader_, nullptr, nullptr);
    context_->DSGetShader(&domain_shader_, nullptr, nullptr);
    context_->GSGetShader(&geometry_shader_, nullptr, nullptr);
    context_->PSGetShader(&pixel_shader_, ps_instances_.data(), &ps_instance_count_);
    if (context1_ != nullptr) {
      context1_->PSGetConstantBuffers1(0u, kConstantBuffers, ps_constant_buffers_.data(), ps_first_constants_.data(), ps_num_constants_.data());
    } else {
      context_->PSGetConstantBuffers(0u, kConstantBuffers, ps_constant_buffers_.data());
    }
    context_->PSGetShaderResources(0u, kShaderResources, ps_shader_resources_.data());
    context_->PSGetSamplers(0u, kSamplers, ps_samplers_.data());

    context_->RSGetState(&rasterizer_);
    viewport_count_ = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    context_->RSGetViewports(&viewport_count_, viewports_.data());
    scissor_count_ = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    context_->RSGetScissorRects(&scissor_count_, scissors_.data());

    context_->OMGetBlendState(&blend_, blend_factor_.data(), &sample_mask_);
    context_->OMGetDepthStencilState(&depth_stencil_, &stencil_ref_);
    context_->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, render_targets_.data(), &depth_stencil_view_);
  }

  D3D11StateBackup(const D3D11StateBackup&) = delete;
  D3D11StateBackup& operator=(const D3D11StateBackup&) = delete;

  ~D3D11StateBackup() {
    if (context_ == nullptr) return;
    // Unbind the mod's render targets first: D3D11 silently drops a shader resource bind of a
    // resource still bound as render target (the GI writes into the light buffer the composite
    // then reads at t3; restored in the other order the composite saw no light at all).
    context_->OMSetRenderTargets(0u, nullptr, nullptr);
    context_->IASetInputLayout(input_layout_);
    context_->IASetPrimitiveTopology(topology_);
    context_->IASetVertexBuffers(0u, kVertexBuffers, vertex_buffers_.data(), strides_.data(), offsets_.data());
    context_->IASetIndexBuffer(index_buffer_, index_format_, index_offset_);

    context_->VSSetShader(vertex_shader_, vs_instances_.data(), vs_instance_count_);
    if (context1_ != nullptr) {
      context1_->VSSetConstantBuffers1(0u, kConstantBuffers, vs_constant_buffers_.data(), vs_first_constants_.data(), vs_num_constants_.data());
    } else {
      context_->VSSetConstantBuffers(0u, kConstantBuffers, vs_constant_buffers_.data());
    }
    context_->HSSetShader(hull_shader_, nullptr, 0u);
    context_->DSSetShader(domain_shader_, nullptr, 0u);
    context_->GSSetShader(geometry_shader_, nullptr, 0u);
    context_->PSSetShader(pixel_shader_, ps_instances_.data(), ps_instance_count_);
    if (context1_ != nullptr) {
      context1_->PSSetConstantBuffers1(0u, kConstantBuffers, ps_constant_buffers_.data(), ps_first_constants_.data(), ps_num_constants_.data());
    } else {
      context_->PSSetConstantBuffers(0u, kConstantBuffers, ps_constant_buffers_.data());
    }
    context_->PSSetShaderResources(0u, kShaderResources, ps_shader_resources_.data());
    context_->PSSetSamplers(0u, kSamplers, ps_samplers_.data());

    context_->RSSetState(rasterizer_);
    context_->RSSetViewports(viewport_count_, viewports_.data());
    context_->RSSetScissorRects(scissor_count_, scissors_.data());

    context_->OMSetBlendState(blend_, blend_factor_.data(), sample_mask_);
    context_->OMSetDepthStencilState(depth_stencil_, stencil_ref_);
    context_->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, render_targets_.data(), depth_stencil_view_);

    // The getters add references.
    Release(input_layout_);
    for (auto* buffer : vertex_buffers_) Release(buffer);
    Release(index_buffer_);
    Release(vertex_shader_);
    for (UINT i = 0; i < vs_instance_count_; ++i) Release(vs_instances_[i]);
    for (auto* buffer : vs_constant_buffers_) Release(buffer);
    Release(hull_shader_);
    Release(domain_shader_);
    Release(geometry_shader_);
    Release(pixel_shader_);
    for (UINT i = 0; i < ps_instance_count_; ++i) Release(ps_instances_[i]);
    for (auto* buffer : ps_constant_buffers_) Release(buffer);
    for (auto* view : ps_shader_resources_) Release(view);
    for (auto* sampler : ps_samplers_) Release(sampler);
    Release(rasterizer_);
    Release(blend_);
    Release(depth_stencil_);
    for (auto* view : render_targets_) Release(view);
    Release(depth_stencil_view_);
    Release(context1_);
  }

 private:
  static constexpr UINT kVertexBuffers = 4u;
  static constexpr UINT kConstantBuffers = D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT;
  static constexpr UINT kShaderResources = 16u;
  static constexpr UINT kSamplers = D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT;
  static constexpr UINT kClassInstances = 256u;

  template <typename T>
  static void Release(T* object) {
    if (object != nullptr) object->Release();
  }

  ID3D11DeviceContext* context_ = nullptr;
  ID3D11DeviceContext1* context1_ = nullptr;

  ID3D11InputLayout* input_layout_ = nullptr;
  D3D11_PRIMITIVE_TOPOLOGY topology_ = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
  std::array<ID3D11Buffer*, kVertexBuffers> vertex_buffers_ = {};
  std::array<UINT, kVertexBuffers> strides_ = {};
  std::array<UINT, kVertexBuffers> offsets_ = {};
  ID3D11Buffer* index_buffer_ = nullptr;
  DXGI_FORMAT index_format_ = DXGI_FORMAT_UNKNOWN;
  UINT index_offset_ = 0u;

  ID3D11VertexShader* vertex_shader_ = nullptr;
  std::array<ID3D11ClassInstance*, kClassInstances> vs_instances_ = {};
  UINT vs_instance_count_ = kClassInstances;
  std::array<ID3D11Buffer*, kConstantBuffers> vs_constant_buffers_ = {};
  std::array<UINT, kConstantBuffers> vs_first_constants_ = {};
  std::array<UINT, kConstantBuffers> vs_num_constants_ = {};
  ID3D11HullShader* hull_shader_ = nullptr;
  ID3D11DomainShader* domain_shader_ = nullptr;
  ID3D11GeometryShader* geometry_shader_ = nullptr;
  ID3D11PixelShader* pixel_shader_ = nullptr;
  std::array<ID3D11ClassInstance*, kClassInstances> ps_instances_ = {};
  UINT ps_instance_count_ = kClassInstances;
  std::array<ID3D11Buffer*, kConstantBuffers> ps_constant_buffers_ = {};
  std::array<UINT, kConstantBuffers> ps_first_constants_ = {};
  std::array<UINT, kConstantBuffers> ps_num_constants_ = {};
  std::array<ID3D11ShaderResourceView*, kShaderResources> ps_shader_resources_ = {};
  std::array<ID3D11SamplerState*, kSamplers> ps_samplers_ = {};

  ID3D11RasterizerState* rasterizer_ = nullptr;
  UINT viewport_count_ = 0u;
  std::array<D3D11_VIEWPORT, D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE> viewports_ = {};
  UINT scissor_count_ = 0u;
  std::array<D3D11_RECT, D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE> scissors_ = {};

  ID3D11BlendState* blend_ = nullptr;
  std::array<FLOAT, 4> blend_factor_ = {};
  UINT sample_mask_ = 0xFFFFFFFFu;
  ID3D11DepthStencilState* depth_stencil_ = nullptr;
  UINT stencil_ref_ = 0u;
  std::array<ID3D11RenderTargetView*, D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT> render_targets_ = {};
  ID3D11DepthStencilView* depth_stencil_view_ = nullptr;
};

void OnSceneToBackBufferDrawn(reshade::api::command_list* cmd_list) {
  const bool finish = shader_injection.custom_film_grain != 0.f || shader_injection.custom_sharpening > 0.f;
  if ((!finish && render_reshade_before_ui == 0.f) || scene_passes_done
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

  auto& passes = scene_passes;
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
      DestroyScenePasses(device);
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
      DestroyScenePasses(device);
      return;
    }
    passes.target = rtv;
    SetupScenePass(&passes.finish, rtv, passes.scratch_srv, image_format, __scene_finish, image_desc);
  }
  const bool effects = back_buffer.handle != 0u;
  if (effects && passes.back_buffer_rtv.handle == 0u && !SetupReShadePasses(device, back_buffer, rtv, image_desc)) {
    DestroyScenePasses(device);
    return;
  }

  const D3D11StateBackup state_backup(reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native()));
  cmd_list->copy_resource(image, passes.scratch);
  if (effects && passes.decode.Render(cmd_list)) {
    scene_passes_done = true;
    for (auto* runtime : runtimes) {
      runtime->render_effects(cmd_list, passes.back_buffer_rtv, passes.back_buffer_rtv);
    }
    cmd_list->copy_resource(back_buffer, passes.effects_copy);
    passes.encode.Render(cmd_list);
  } else if (finish && passes.finish.Render(cmd_list)) {
    scene_passes_done = true;
  }
}

// Cutscene letterbox on displays wider than 16:9: the game renders the full width, then draws both
// bars as one indexed draw (2 quads, 12 indices) of its generic sprite shader 0xF902BB07 into the
// back buffer, right after the scene copy. The shader is used elsewhere too (offscreen, 3 vertices).
float remove_cutscene_letterbox = 0.f;

bool OnDrawIndexedLetterbox(reshade::api::command_list* cmd_list, uint32_t index_count, uint32_t, uint32_t,
                            int32_t, uint32_t) {
  if (remove_cutscene_letterbox == 0.f || index_count != 12u) return false;
  return renodx::utils::state::GetCurrentShaderHash(cmd_list, reshade::api::pipeline_stage::pixel_shader) == 0xF902BB07u
         && renodx::utils::swapchain::HasBackBufferRenderTarget(cmd_list);
}

void OnDestroyResource(reshade::api::device* device, reshade::api::resource resource) {
  if (resource.handle != 0u && resource.handle == ao_debug.resource.handle) ReleaseAoDebugView(device);
}

void OnDestroyDeviceAoDebug(reshade::api::device* device) {
  ReleaseAoDebugView(device);
}

// Bounce light into the game's light buffer before the background composite (gi.hpp); the
// composite's pipeline state is restored before its own draw.
// A/B test of the mod's copy of the background composite (Composite_0x3ED01E99; composite.hpp binds
// its ambient probes and the screen space reflections). SSR needs the copy too.
float replace_composite = 0.f;

bool ReplaceComposite(reshade::api::command_list*) {
  return replace_composite != 0.f || ssr::Enabled();
}

// Water reflections: the mod's trace and mix in the game's half resolution water chain
// (water_reflection_trace.hlsli, WaterReflectionMix_0x8DBE0BBF). Off = vanilla.
float water_reflections = 1.f;

bool ReplaceWaterReflections(reshade::api::command_list*) {
  return water_reflections != 0.f;
}

bool OnBackgroundCompositeDraw(reshade::api::command_list* cmd_list) {
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  scene_color::OnBackgroundCompositeDraw(context);
  // SSR first: it reads the composite's pixel shader views, which the GI's draw into the light
  // buffer replaces (restored by the backup). SSR itself only runs compute passes (own backup).
  ssr::OnBackgroundCompositeDraw(cmd_list);
  if (gi::Enabled() && !gi::state.ran_this_frame) {
    const D3D11StateBackup state_backup(context);
    gi::OnBackgroundCompositeDraw(cmd_list);
  }
  // Behind both: this frame's view positions for next frame's reprojection checks.
  if (ssr::Ran() || (gi::Enabled() && gi::state.ran_this_frame)) previous_positions::Copy(context);
  composite::OnDraw(cmd_list, ReplaceComposite(cmd_list), ssr::CompositeView(cmd_list));
  return true;
}

renodx::mods::shader::CustomShaders custom_shaders = {
    {0x85E777EF,
     {
         .crc32 = 0x85E777EF,
         .code = __0x85E777EF,
         .on_draw = &OnToneMapDraw,
         .on_drawn = &OnToneMapDrawn,
     }},  // Tone map (luminance tint LUT), motion blur inputs at t20/t21, AO / GI debug views at t10 / t11
    CustomShaderEntry(0xF8F57F0A),  // Saturate copy (SDR clip)
    {0x1F264D17,
     {
         .crc32 = 0x1F264D17,
         .code = __0x1F264D17,
         .on_draw = &OnDebugViewsDraw,
         .on_drawn = &OnDebugViewsDrawn,
     }},  // Color grading LUT + filters (7.2+), AO / GI debug views
    {0xB88AE7DF,
     {
         .crc32 = 0xB88AE7DF,
         .code = __0xB88AE7DF,
         .on_replace = &OnAoMainPass,
         .on_drawn = &OnAoMainPassDrawn,
     }},  // AO main pass (XeGTAO -> GT-VBAO), full res main + denoise + sky occlusion behind it
    {0x595895C7,
     {
         .crc32 = 0x595895C7,
         .on_draw = &OnAoTemporalDraw,
         .on_drawn = &ao_full::OnTemporalPassDrawn,
     }},  // AO temporal pass (not replaced), full res temporal behind it
    {0x4C699FFE,
     {
         .crc32 = 0x4C699FFE,
         .on_drawn = &motion_blur::OnVelocityPassDrawn,
     }},  // Velocity buffer (not replaced), camera only velocity behind it (motion blur split)
    {0x18A005E9,
     {
         .crc32 = 0x18A005E9,
         .on_draw = &ao_full::OnViewDepthDraw,
     }},  // Full res view depth (not replaced), capture of full res depth + normals
    {0xD31DE90F,
     {
         .crc32 = 0xD31DE90F,
         .code = __0xD31DE90F,
         .on_drawn = &bloom::OnBrightPassDrawn,
     }},  // Bloom bright pass (threshold, knee), bloom pyramid behind it
    {0x1E38C801,
     {
         .crc32 = 0x1E38C801,
         .code = __0x1E38C801,
         .on_draw = &bloom::OnMergeDraw,
         .on_drawn = &bloom::OnMergeDrawn,
     }},  // Bloom merge (strength, saturation), pyramid result at t20
    CustomShaderEntry(0xFE5B6B3E),  // Bloom pass 1 vs (radius)
    CustomShaderEntry(0x9B242D09),  // Bloom pass 2 vs (radius)
    CustomShaderEntry(0xCDC56365),  // Vignette
    // Scene copy into the back buffer (behind DLSS / without), vignette composite: ReShade before UI
    {0x6CFFD968, {.crc32 = 0x6CFFD968, .on_drawn = &OnSceneToBackBufferDrawn}},
    {0xB0CE42B9, {.crc32 = 0xB0CE42B9, .on_drawn = &OnSceneToBackBufferDrawn}},
    {0x712EB335, {.crc32 = 0x712EB335, .on_drawn = &OnSceneToBackBufferDrawn}},
    {0xB5910EBC, {.crc32 = 0xB5910EBC, .on_drawn = &pupils::OnAdaptationDrawn}},  // eye adaptation (1x1)
    // GI and SSR: previous frame's scene copied before the bloom is added (scene_color.hpp).
    {0x749A1AA3, {.crc32 = 0x749A1AA3, .on_draw = &scene_color::OnBloomCompositeDraw}},
    // Fullscreen fog (both variants): replaced only while Fog Strength / Hue Preservation differ from
    // vanilla; Hue Preservation gets the scene before the fog at t20 (fog.hpp).
    {0x57A9C406,
     {
         .crc32 = 0x57A9C406,
         .code = __0x57A9C406,
         .on_replace = &fog::OnReplace,
         .on_draw = &fog::OnDraw,
         .on_drawn = &fog::OnDrawn,
     }},
    {0xDB1A07BF,
     {
         .crc32 = 0xDB1A07BF,
         .code = __0xDB1A07BF,
         .on_replace = &fog::OnReplace,
         .on_draw = &fog::OnDraw,
         .on_drawn = &fog::OnDrawn,
     }},
    // The game's own screen space reflections ("Real-time Reflections"), after the background
    // composite: specular weight, Hi-Z trace, 5x blur, resolve, blend onto the scene. Skipped while
    // the mod's SSR ran this frame (both would reflect, and the work would be wasted). Their
    // targets are read by nothing else; the normal buffer pass 0x9BDF8B36 stays (water reads it).
#define GAME_SSR_ENTRY(crc) {crc, {.crc32 = crc, .on_draw = [](reshade::api::command_list*) { return !ssr::Ran(); }}}
    GAME_SSR_ENTRY(0xDA88B885),  // specular weight
    GAME_SSR_ENTRY(0xD6B8B50C),  // Hi-Z trace
    GAME_SSR_ENTRY(0x3F769FD2),  // blur
    GAME_SSR_ENTRY(0x1EEB542F),  // blur
    GAME_SSR_ENTRY(0xBE761260),  // resolve by roughness
    GAME_SSR_ENTRY(0x79367196),  // blend onto the scene
#undef GAME_SSR_ENTRY
    // Water reflections (half resolution chain: mask 0x5F3C7F36, trace, 2x blur, mix; the water
    // surface shaders read the result). Trace and mix are the mod's while Water Reflections is on.
#define WATER_REFLECTION_ENTRY(crc) {crc, {.crc32 = crc, .code = __##crc, .on_replace = &ReplaceWaterReflections}}
    WATER_REFLECTION_ENTRY(0x5901A900),  // trace, 64 steps
    WATER_REFLECTION_ENTRY(0xC7460E51),  // trace, 32 steps (lower setting)
    WATER_REFLECTION_ENTRY(0x8DBE0BBF),  // mix of trace and blur
#undef WATER_REFLECTION_ENTRY
    {0x3ED01E99,
     {
         .crc32 = 0x3ED01E99,
         .code = __0x3ED01E99,
         .on_replace = &ReplaceComposite,
         .on_draw = &OnBackgroundCompositeDraw,
         .on_drawn = &composite::OnDrawn,
     }},  // Background composite: GI and SSR passes before it; the mod's copy with SSR (or the A/B test)
    CustomShaderEntry(0xF6E81A1B),  // Fullscreen gamma + filter LUT
    // Sun light (light pre-pass): diffuse BRDF and contact shadows. Every variant binds the material
    // G-buffers 1/2 at t4/t5 and captures them for the point lights drawn after it.
#define SUN_LIGHT_ENTRY(crc) {crc, {.crc32 = crc, .code = __##crc, .on_draw = &OnSunLightDraw<4u>}}
    SUN_LIGHT_ENTRY(0x9DC59665),  // opaque, 3 fake specular lights (main)
    SUN_LIGHT_ENTRY(0xEEB01C17),  // opaque, 2 fake specular lights
    SUN_LIGHT_ENTRY(0xEFF706B6),  // opaque, 1 fake specular light
    SUN_LIGHT_ENTRY(0xABA675C4),  // semi transparent layer
    SUN_LIGHT_ENTRY(0x5FA9D33C),  // underwater
    SUN_LIGHT_ENTRY(0x0E4B9506),  // underwater, 1 fake specular light
    SUN_LIGHT_ENTRY(0x71EEC21F),  // underwater, 2 fake specular lights
    SUN_LIGHT_ENTRY(0x6A2EEAD2),  // underwater, 3 fake specular lights
#undef SUN_LIGHT_ENTRY
};

const float TONE_MAP_TYPE_PSYCHOV = 2.f;
const float TONE_MAP_TYPE_RENODRT = 3.f;  // = renodx::draw::TONE_MAP_TYPE_RENO_DRT
const float TONE_MAP_TYPE_PRISM = 4.f;

bool IsToneMapperActive() { return shader_injection.tone_map_type >= TONE_MAP_TYPE_PSYCHOV; }
bool IsRenoDrt() { return shader_injection.tone_map_type == TONE_MAP_TYPE_RENODRT; }
// Highlight Saturation, Blowout, Flare and White Clip are shared by RenoDRT and Prism.
bool IsRenoDrtOrPrism() { return IsRenoDrt() || shader_injection.tone_map_type == TONE_MAP_TYPE_PRISM; }

renodx::utils::settings::Setting* output_mode_setting = nullptr;
renodx::utils::settings::Setting* peak_nits_setting = nullptr;
renodx::utils::settings::Setting* tone_map_setting = nullptr;
renodx::utils::settings::Setting* game_nits_setting = nullptr;
renodx::utils::settings::Setting* ui_nits_setting = nullptr;

bool IsHdrDisplay() { return shader_injection.custom_sdr_display == 0.f; }
float active_output_mode = 0.f;

// Simple hides the fine tuning sliders (their values still apply).
float settings_mode = 0.f;
bool IsAdvancedMode() { return settings_mode != 0.f; }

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
AoModeValues ao_vanilla_values = {.strength = 1.f, .radius = 1.f};
AoModeValues ao_gtvbao_values;
AoModeValues ao_cortao_values;

// Resolution stays visible (greyed out) with CORTAO, so the sliders below don't jump; its tooltip
// then says why.
renodx::utils::settings::Setting* ao_resolution_setting = nullptr;
constexpr const char* AO_RESOLUTION_TOOLTIP =
    "Half: in the game's passes (half resolution, as vanilla).\n"
    "Full: the mod's own passes at full resolution (main, denoise, temporal), replaces the game's result.\n"
    "Falls back to half automatically if the game's full res inputs are not found.";
constexpr const char* AO_RESOLUTION_CORTAO_TOOLTIP =
    "CORTAO always runs at full resolution. This switch only applies to GT-VBAO.";
constexpr const char* AO_RESOLUTION_VANILLA_TOOLTIP =
    "Half: the game's own AO (half resolution, unchanged).\n"
    "Full: the game's XeGTAO at full resolution in the mod's own passes (main, denoise, temporal), needed for\n"
    "Sky Occlusion. Finer detail and the mod's temporal filter, so it looks a little different from Half; costs more.\n"
    "Falls back to half automatically if the game's full res inputs are not found.";

AoModeValues& AoValues(float mode) {
  if (mode == ao_full::kModeVanilla) return ao_vanilla_values;
  if (mode == ao_full::kModeGtvbao) return ao_gtvbao_values;
  return ao_cortao_values;
}

// Menu values that reach the shaders combined (the shaders keep their encoding): Diffuse BRDF 4 =
// lights off (debug), point light contact shadows 2 = their mask (debug).
float brdf_diffuse = 3.f;
float brdf_lights_off = 0.f;
float sss_point_lights = 1.f;
float sss_point_lights_mask = 0.f;
float remember_preset = 0.f;  // global setting: restore the last active preset at start

void ApplyDerivedSettings() {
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

renodx::utils::settings::Setting* AoModeSetting(float mode, renodx::utils::settings::Setting setting) {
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

bool IsAoModeAdvanced(float mode) { return shader_injection.custom_ao_mode == mode && IsAdvancedMode(); }

renodx::utils::settings::Setting* AoQualitySetting(float mode) {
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

renodx::utils::settings::Setting* AoStrengthSetting(float mode) {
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

renodx::utils::settings::Setting* AoRadiusSetting(float mode) {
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

bool SkyOcclusionAvailable() {
  return shader_injection.custom_ao_mode == ao_full::kModeCortao || shader_injection.custom_ao_resolution != 0.f;
}

renodx::utils::settings::Setting* SkyOcclusionToggleSetting(float mode) {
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

renodx::utils::settings::Setting* SkyOcclusionSetting(float mode) {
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

renodx::utils::settings::Setting* SkyOcclusionRangeSetting(float mode) {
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

renodx::utils::settings::Setting* SkyOcclusionQualitySetting(float mode) {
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

renodx::utils::settings::Settings settings = {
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
        // Drawn right after: Prism only in advanced mode, or while it is selected (so it can be
        // switched away from, and the label exists for the selected value).
        .is_visible = []() {
          tone_map_setting->labels.resize(
              (IsAdvancedMode() || tone_map_setting->value_as_int >= static_cast<int>(TONE_MAP_TYPE_PRISM)) ? 5u : 4u, "Prism");
          return true;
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
        .binding = &render_reshade_before_ui,
        .value_type = renodx::utils::settings::SettingValueType::BOOLEAN,
        .default_value = 0.f,
        .label = "ReShade Before UI",
        .section = "Effects",
        .tooltip = "Renders the ReShade effects onto the game image before the UI is drawn.\n"
                   "Where the game draws no scene (loading screens), they run at the end of the frame as usual.",
    },
    new renodx::utils::settings::Setting{
        .key = "FxBloom",
        .binding = &shader_injection.custom_bloom,
        .default_value = 100.f,
        .label = "Bloom",
        .section = "Bloom",
        .tooltip = "Linear scale of the game's bloom. 100 = vanilla, 0 = off.",
        .max = 200.f,
        .parse = [](float value) { return value * 0.01f; },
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
                   "Both use the game's threshold and the settings below.",
        .labels = {"Vanilla", "Pyramid"},
    },
    new renodx::utils::settings::Setting{
        .key = "FxBloomSaturation",
        .binding = &shader_injection.custom_bloom_saturation,
        .default_value = 50.f,
        .label = "Bloom Saturation",
        .section = "Bloom",
        .tooltip = "Brightness driven color push of the bloom. 50 = vanilla, lower is greyer, higher more colorful.",
        .max = 100.f,
        .parse = [](float value) { return value * 0.02f; },
        .is_visible = &IsAdvancedMode,
    },
    new renodx::utils::settings::Setting{
        .key = "FxBloomThreshold",
        .binding = &shader_injection.custom_bloom_threshold,
        .default_value = 0.f,
        .label = "Bloom Threshold Lift",
        .section = "Bloom",
        .tooltip = "Added to the game's bloom threshold. 0 = vanilla, higher stops mid-bright surfaces from glowing.",
        .max = 1.f,
        .format = "%.2f",
        .is_visible = &IsAdvancedMode,
    },
    new renodx::utils::settings::Setting{
        .key = "FxBloomKnee",
        .binding = &shader_injection.custom_bloom_knee,
        .default_value = 0.f,
        .label = "Bloom Knee",
        .section = "Bloom",
        .tooltip = "Soft transition around the threshold. A lifted threshold already gets half its lift as knee.",
        .max = 1.f,
        .format = "%.2f",
        .is_visible = &IsAdvancedMode,
    },
    new renodx::utils::settings::Setting{
        .key = "FxBloomRadius",
        .binding = &shader_injection.custom_bloom_radius,
        .default_value = 100.f,
        .label = "Bloom Radius",
        .section = "Bloom",
        .tooltip = "Radius of the game's bloom. Pyramid: how much of the glow goes to the wide levels.\n"
                   "Above 100 the glow spreads further than the game's.",
        .max = 200.f,
        .parse = [](float value) { return value * 0.01f; },
        .is_visible = &IsAdvancedMode,
    },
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
        .on_change = []() { renodx::utils::settings::ResetSettings(); },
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

void OnPresetOff() {
  renodx::utils::settings::UpdateSettings({
      {"ToneMapType", 0.f},
      {"ToneMapPeakNits", 203.f},
      {"ToneMapGameNits", 203.f},
      {"ToneMapUINits", 203.f},
      {"WhitePoint", 0.f},
      {"ColorGradeExposure", 1.f},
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

bool initialized = false;
bool use_hdr10 = false;
HMODULE addon_module = nullptr;

// RenoDX always starts on preset 1; the active preset is stored and, with Remember Last Preset
// (global setting, off by default like other RenoDX mods), restored at the next start.
void OnPresetChanged() {
  ApplyDerivedSettings();
  reshade::set_config_value(nullptr, renodx::utils::settings::global_name.c_str(), "SelectedPreset",
                            renodx::utils::settings::preset_index);
}


// Preset hotkeys (global, unbound by default): one key per preset (Off, 1, 2, 3), optionally with
// Ctrl / Shift / Alt. Stored as virtual key | 0x100 Ctrl | 0x200 Shift | 0x400 Alt in the renodx
// config section (PresetHotkey0..3). Bound on the Info page; checked every frame, also with the
// overlay closed, but not while a text field of the overlay has the keyboard.
constexpr uint32_t kHotkeyCtrl = 0x100u;
constexpr uint32_t kHotkeyShift = 0x200u;
constexpr uint32_t kHotkeyAlt = 0x400u;
std::array<uint32_t, 4> preset_hotkeys = {};
int hotkey_capture = -1;              // preset whose key is being set, -1 = none
uint64_t hotkey_capture_tick = 0u;    // last frame the capture was drawn: left the page, closed: cancelled
bool hotkey_capture_done = false;     // the key just bound must not also switch presets

std::string HotkeyName(uint32_t hotkey) {
  if (hotkey == 0u) return "None";
  std::string name;
  if ((hotkey & kHotkeyCtrl) != 0u) name += "Ctrl + ";
  if ((hotkey & kHotkeyShift) != 0u) name += "Shift + ";
  if ((hotkey & kHotkeyAlt) != 0u) name += "Alt + ";
  const UINT key = hotkey & 0xFFu;
  LONG scan_code = static_cast<LONG>(MapVirtualKeyW(key, MAPVK_VK_TO_VSC)) << 16;
  // Keys of the extended block (arrows, Insert ... Page Down, numpad divide) need the extended bit.
  if ((key >= VK_PRIOR && key <= VK_DOWN) || key == VK_INSERT || key == VK_DELETE || key == VK_DIVIDE) {
    scan_code |= 1 << 24;
  }
  // Wide name converted to UTF-8 for ImGui (the ANSI one breaks keys like Ä on German layouts).
  std::array<wchar_t, 64> key_name = {};
  std::array<char, 256> utf8 = {};
  if (GetKeyNameTextW(scan_code, key_name.data(), static_cast<int>(key_name.size())) > 0
      && WideCharToMultiByte(CP_UTF8, 0, key_name.data(), -1, utf8.data(), static_cast<int>(utf8.size()), nullptr, nullptr) > 0) {
    name += utf8.data();
  } else {
    name += "Key " + std::to_string(key);
  }
  return name;
}

void SwitchPreset(int preset) {
  if (preset == renodx::utils::settings::preset_index) return;
  renodx::utils::settings::preset_index = preset;
  if (preset == 0) {
    OnPresetOff();
  } else {
    renodx::utils::settings::LoadSettings(renodx::utils::settings::GetCurrentPresetName());
  }
  OnPresetChanged();
}

uint32_t HeldModifiers(reshade::api::effect_runtime* runtime) {
  return (runtime->is_key_down(VK_CONTROL) ? kHotkeyCtrl : 0u) | (runtime->is_key_down(VK_SHIFT) ? kHotkeyShift : 0u)
         | (runtime->is_key_down(VK_MENU) ? kHotkeyAlt : 0u);
}

void OnReShadePresent(reshade::api::effect_runtime* runtime) {
  if (hotkey_capture >= 0 && GetTickCount64() - hotkey_capture_tick > 200u) hotkey_capture = -1;
  if (hotkey_capture_done) {
    hotkey_capture_done = false;
    return;
  }
  if (hotkey_capture >= 0 || GetTickCount64() - menu::text_input_tick < 200u) return;
  const uint32_t modifiers = HeldModifiers(runtime);
  for (int preset = 0; preset < static_cast<int>(preset_hotkeys.size()); ++preset) {
    const uint32_t hotkey = preset_hotkeys[preset];
    if (hotkey != 0u && (hotkey & ~0xFFu) == modifiers && runtime->is_key_pressed(hotkey & 0xFFu)) {
      SwitchPreset(preset);
      return;
    }
  }
}

// Text fields anywhere in the ReShade overlay (its own search, other add-ons) keep the hotkeys quiet.
void OnReShadeOverlay(reshade::api::effect_runtime*) {
  if (ImGui::GetIO().WantTextInput) menu::text_input_tick = GetTickCount64();
}

void DrawPresetHotkeys(reshade::api::effect_runtime* runtime) {
  ImGui::SeparatorText("Preset Hotkeys");
  hotkey_capture_tick = GetTickCount64();
  if (hotkey_capture >= 0) {
    // First key pressed that isn't a modifier or a mouse button. Escape cancels (ReShade also closes
    // its overlay on Escape, so the Cancel button is the way to stay in the menu).
    for (uint32_t key = 0x08u; key <= 0xFEu; ++key) {
      if ((key >= VK_SHIFT && key <= VK_MENU) || (key >= VK_LSHIFT && key <= VK_RMENU) || key == VK_LWIN || key == VK_RWIN) {
        continue;
      }
      if (!runtime->is_key_pressed(key)) continue;
      if (key != VK_ESCAPE) {
        preset_hotkeys[hotkey_capture] = key | HeldModifiers(runtime);
        reshade::set_config_value(nullptr, renodx::utils::settings::global_name.c_str(),
                                  ("PresetHotkey" + std::to_string(hotkey_capture)).c_str(), preset_hotkeys[hotkey_capture]);
      }
      hotkey_capture = -1;
      hotkey_capture_done = true;
      break;
    }
  }
  static constexpr std::array<const char*, 4> kPresetNames = {"Off", "Preset 1", "Preset 2", "Preset 3"};
  for (int preset = 0; preset < static_cast<int>(preset_hotkeys.size()); ++preset) {
    ImGui::PushID(preset);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(kPresetNames[preset]);
    ImGui::SameLine(ImGui::GetFontSize() * 6.f);
    const bool capturing = hotkey_capture == preset;
    if (ImGui::Button((capturing ? "Press a key..." : HotkeyName(preset_hotkeys[preset]).c_str()),
                      ImVec2(ImGui::GetFontSize() * 14.f, 0.f))) {
      hotkey_capture = capturing ? -1 : preset;
    }
    if (ImGui::IsItemHovered()) {
      ImGui::SetTooltip("Click, then press a key (Ctrl, Shift and Alt can be held with it).\n"
                        "The game sees the key too: prefer combinations like Ctrl + F1.");
    }
    if (capturing) {
      ImGui::SameLine();
      if (ImGui::Button("Cancel")) hotkey_capture = -1;
    } else if (preset_hotkeys[preset] != 0u) {
      ImGui::SameLine();
      if (ImGui::Button("Clear")) {
        preset_hotkeys[preset] = 0u;
        reshade::set_config_value(nullptr, renodx::utils::settings::global_name.c_str(),
                                  ("PresetHotkey" + std::to_string(preset)).c_str(), 0u);
      }
    }
    ImGui::PopID();
  }
  ImGui::Spacing();
}

// Info page of the menu: what a bug report needs. Each value can be clicked to copy it, or all at once.
void DrawInfo(reshade::api::effect_runtime* runtime) {
  std::vector<std::pair<std::string, std::string>> rows;
  auto* device = runtime->get_device();
  std::array<char, 256> gpu = {};
  if (device->get_property(reshade::api::device_properties::description, gpu.data())) {
    gpu.back() = '\0';
    rows.emplace_back("GPU", gpu.data());
  }
  uint32_t vendor = 0u;
  uint32_t driver = 0u;
  device->get_property(reshade::api::device_properties::vendor_id, &vendor);
  if (vendor == 0x10DEu && device->get_property(reshade::api::device_properties::driver_version, &driver) && driver != 0u) {
    rows.emplace_back("NVIDIA driver", std::to_string(driver / 100u) + "." + (driver % 100u < 10u ? "0" : "") + std::to_string(driver % 100u));
  }
  uint32_t width = 0u;
  uint32_t height = 0u;
  runtime->get_screenshot_width_and_height(&width, &height);
  rows.emplace_back("Resolution", std::to_string(width) + " x " + std::to_string(height));
  rows.emplace_back("Display", (IsHdrDisplay() ? "HDR (Windows HDR on)" : "SDR (Windows HDR off)"));
  std::string output = (use_hdr10 ? "HDR10" : "scRGB");
  if (output_mode_setting->GetValue() != active_output_mode) {
    output += " (restart pending)";
  }
  rows.emplace_back("Output", output);
  const auto* tone_mapper = renodx::utils::settings::FindSetting("ToneMapType");
  const int tone_mapper_index = std::clamp(static_cast<int>(shader_injection.tone_map_type), 0, static_cast<int>(tone_mapper->labels.size()) - 1);
  rows.emplace_back("Tone mapper", tone_mapper->labels[tone_mapper_index]);
  // The values the shaders use (80 each on an SDR display), not only what the sliders show.
  rows.emplace_back("Brightness in use (nits)",
                    "peak " + std::to_string(static_cast<int>(shader_injection.peak_white_nits))
                        + ", game " + std::to_string(static_cast<int>(shader_injection.diffuse_white_nits))
                        + ", UI " + std::to_string(static_cast<int>(shader_injection.graphics_white_nits)));
  rows.emplace_back("RenoDX FFXIV", menu::LoadedVersion(addon_module));
  rows.emplace_back("ReShade", menu::LoadedVersion(reshade::internal::get_reshade_module_handle()));
  rows.emplace_back("Dalamud", menu::LoadedVersion(GetModuleHandleW(L"Dalamud.Boot.dll")));
  rows.emplace_back("DLSS", menu::LoadedVersion(GetModuleHandleW(L"nvngx_dlss.dll")));

  ImGui::SeparatorText("Your Setup");
  if (ImGui::BeginTable("info", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg | ImGuiTableFlags_NoSavedSettings)) {
    ImGui::TableSetupColumn("Property", ImGuiTableColumnFlags_WidthStretch, 0.4f);
    ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 0.6f);
    for (const auto& [label, value] : rows) {
      menu::InfoRow(label.c_str(), value);
    }
    ImGui::EndTable();
  }
  if (ImGui::Button("Copy all (for bug reports)")) {
    std::string text;
    for (const auto& [label, value] : rows) {
      text += label + ": " + value + "\n";
    }
    ImGui::SetClipboardText(text.c_str());
  }
  ImGui::Spacing();
  DrawPresetHotkeys(runtime);
}

}  // namespace

// scRGB output: the back buffer itself is upgraded to FP16 and converted on present.
// Runs after everything that draws into the back buffer before ReShade's present event,
// including Dalamud's plugin windows, so they get the same decode as the game UI.
struct __declspec(uuid("1228220F-364A-46A2-BB29-1CCE591A018A")) DeviceData {
  std::vector<reshade::api::resource_view> swapchain_rtvs;
  reshade::api::pipeline final_pipeline = {};
  reshade::api::resource final_texture = {};
  reshade::api::resource_view final_texture_view = {};
  reshade::api::sampler final_texture_sampler = {};
  reshade::api::pipeline_layout final_layout = {};
};

constexpr reshade::api::pipeline_layout PIPELINE_LAYOUT{0};

void OnInitDevice(reshade::api::device* device) {
  auto* data = device->create_private_data<DeviceData>();

  {
    std::vector<reshade::api::pipeline_subobject> subobjects;

    reshade::api::shader_desc vs_desc = {};
    vs_desc.code = __final_vertex_shader.data();
    vs_desc.code_size = __final_vertex_shader.size();
    subobjects.push_back({reshade::api::pipeline_subobject_type::vertex_shader, 1, &vs_desc});

    reshade::api::shader_desc ps_desc = {};
    ps_desc.code = __final_pixel_shader.data();
    ps_desc.code_size = __final_pixel_shader.size();
    subobjects.push_back({reshade::api::pipeline_subobject_type::pixel_shader, 1, &ps_desc});

    reshade::api::format format = reshade::api::format::r16g16b16a16_float;
    subobjects.push_back({reshade::api::pipeline_subobject_type::render_target_formats, 1, &format});

    uint32_t num_vertices = 3;
    subobjects.push_back({reshade::api::pipeline_subobject_type::max_vertex_count, 1, &num_vertices});

    auto topology = reshade::api::primitive_topology::triangle_list;
    subobjects.push_back({reshade::api::pipeline_subobject_type::primitive_topology, 1, &topology});

    reshade::api::blend_desc blend_state = {};
    subobjects.push_back({reshade::api::pipeline_subobject_type::blend_state, 1, &blend_state});

    reshade::api::rasterizer_desc rasterizer_state = {};
    rasterizer_state.cull_mode = reshade::api::cull_mode::none;
    subobjects.push_back({reshade::api::pipeline_subobject_type::rasterizer_state, 1, &rasterizer_state});

    reshade::api::depth_stencil_desc depth_stencil_state = {};
    depth_stencil_state.depth_enable = false;
    depth_stencil_state.depth_write_mask = false;
    depth_stencil_state.depth_func = reshade::api::compare_op::always;
    depth_stencil_state.stencil_enable = false;
    subobjects.push_back({reshade::api::pipeline_subobject_type::depth_stencil_state, 1, &depth_stencil_state});

    device->create_pipeline(PIPELINE_LAYOUT, static_cast<uint32_t>(subobjects.size()), subobjects.data(), &data->final_pipeline);
  }

  {
    reshade::api::constant_range constants = {};
    constants.count = sizeof(shader_injection) / 4;  // matches the push in OnPresent
    constants.dx_register_index = 13;
    constants.visibility = reshade::api::shader_stage::vertex | reshade::api::shader_stage::pixel | reshade::api::shader_stage::compute;
    const reshade::api::pipeline_layout_param new_params(constants);
    device->create_pipeline_layout(1, &new_params, &data->final_layout);
  }
}

void OnDestroyDevice(reshade::api::device* device) {
  DestroyScenePasses(device);
  auto* data = device->get_private_data<DeviceData>();
  if (data == nullptr) return;
  device->destroy_pipeline(data->final_pipeline);
  device->destroy_pipeline_layout(data->final_layout);
  device->destroy_private_data<DeviceData>();
}

void OnDestroySwapchain(reshade::api::swapchain* swapchain, bool resize) {
  auto* device = swapchain->get_device();
  auto* data = device->get_private_data<DeviceData>();
  if (data == nullptr) return;

  for (const auto& rtv : data->swapchain_rtvs) {
    device->destroy_resource_view(rtv);
  }
  data->swapchain_rtvs.clear();

  if (data->final_texture_sampler.handle != 0u) {
    device->destroy_sampler(data->final_texture_sampler);
  }
  if (data->final_texture_view.handle != 0u) {
    device->destroy_resource_view(data->final_texture_view);
  }
  if (data->final_texture.handle != 0u) {
    device->destroy_resource(data->final_texture);
  }
  data->final_texture_sampler = {0u};
  data->final_texture_view = {0u};
  data->final_texture = {0u};
}

void OnInitSwapchain(reshade::api::swapchain* swapchain, bool resize) {
  auto* device = swapchain->get_device();
  auto* data = device->get_private_data<DeviceData>();
  if (data == nullptr) return;

  for (uint32_t i = 0; i < swapchain->get_back_buffer_count(); ++i) {
    auto back_buffer_resource = swapchain->get_back_buffer(i);
    auto back_buffer_desc = device->get_resource_desc(back_buffer_resource);
    auto desc = reshade::api::resource_view_desc(reshade::api::resource_view_type::texture_2d, reshade::api::format_to_default_typed(back_buffer_desc.texture.format), 0, 1, 0, 1);
    device->create_resource_view(back_buffer_resource, reshade::api::resource_usage::render_target, desc, &data->swapchain_rtvs.emplace_back());
  }

  auto back_buffer_desc = device->get_resource_desc(swapchain->get_back_buffer(0));
  reshade::api::resource_desc desc = {};
  desc.type = reshade::api::resource_type::texture_2d;
  desc.texture = {
      back_buffer_desc.texture.width,
      back_buffer_desc.texture.height,
      1,
      1,
      reshade::api::format_to_typeless(back_buffer_desc.texture.format),
      1,
  };
  desc.heap = reshade::api::memory_heap::gpu_only;
  desc.usage = reshade::api::resource_usage::copy_dest | reshade::api::resource_usage::shader_resource;
  desc.flags = reshade::api::resource_flags::none;
  const bool ok = device->create_resource(desc, nullptr, reshade::api::resource_usage::shader_resource, &data->final_texture)
                  && device->create_resource_view(data->final_texture, reshade::api::resource_usage::shader_resource, reshade::api::resource_view_desc(reshade::api::format_to_default_typed(desc.texture.format)), &data->final_texture_view)
                  && device->create_sampler({}, &data->final_texture_sampler);
  if (!ok) {
    // OnPresent skips the final pass without render targets.
    reshade::log::message(reshade::log::level::error, "ffxiv: failed to create the final pass resources");
    OnDestroySwapchain(swapchain, resize);
  }
}


// Windows HDR on/off can change at any time (Win+Alt+B): checked about every 2 seconds.
// With HDR off, SDR white is scRGB 1.0 = 80 nits, so all three brightness values are 80.
void UpdateDisplayMode(reshade::api::swapchain* swapchain) {
  static uint32_t frames_until_check = 0u;
  if (frames_until_check == 0u) {
    frames_until_check = 120u;
    auto info = renodx::utils::swapchain::GetDisplayInfo(swapchain);
    if (info.display_config.has_value()) {  // keep the last state if the display can't be queried
      const bool sdr = !info.hdr_supported || !info.hdr_enabled;
      if (!sdr && !IsHdrDisplay()) {
        shader_injection.peak_white_nits = peak_nits_setting->GetValue();
        shader_injection.diffuse_white_nits = game_nits_setting->GetValue();
        shader_injection.graphics_white_nits = ui_nits_setting->GetValue();
      }
      shader_injection.custom_sdr_display = sdr ? 1.f : 0.f;
    }
  }
  --frames_until_check;
  if (!IsHdrDisplay()) {  // every frame: presets and resets write the bound values
    shader_injection.peak_white_nits = 80.f;
    shader_injection.diffuse_white_nits = 80.f;
    shader_injection.graphics_white_nits = 80.f;
  }
}

// Runs in both output modes (the final pass below only with scRGB).
void OnPresentAlways(reshade::api::command_queue* queue, reshade::api::swapchain* swapchain, const reshade::api::rect* source_rect, const reshade::api::rect* dest_rect, uint32_t dirty_rect_count, const reshade::api::rect* dirty_rects) {
  UpdateDisplayMode(swapchain);
  ApplyDerivedSettings();
  static uint32_t frame = 0u;
  shader_injection.custom_frame_index = static_cast<float>(++frame % 64u);
  // Captured again each frame by the AO temporal pass (before the tone map). Without it (game AO
  // off, some cutscenes) the old views would stay, the game may reuse those textures.
  motion_blur_inputs = {};
  scene_passes_done = false;
  light_gbuffers = {};

  // Smoothed frame time for the motion blur shutter.
  static auto last = std::chrono::steady_clock::now();
  const auto now = std::chrono::steady_clock::now();
  const float ms = std::clamp(std::chrono::duration<float, std::milli>(now - last).count(), 1.f, 100.f);
  last = now;
  shader_injection.custom_frame_time_ms = shader_injection.custom_frame_time_ms <= 0.f
                                              ? ms
                                              : shader_injection.custom_frame_time_ms + (ms - shader_injection.custom_frame_time_ms) * 0.1f;
}

void OnPresent(reshade::api::command_queue* queue, reshade::api::swapchain* swapchain, const reshade::api::rect* source_rect, const reshade::api::rect* dest_rect, uint32_t dirty_rect_count, const reshade::api::rect* dirty_rects) {
  auto* device = queue->get_device();
  auto* cmd_list = queue->get_immediate_command_list();
  auto* data = device->get_private_data<DeviceData>();
  if (data == nullptr || data->swapchain_rtvs.empty()) return;

  auto back_buffer_resource = swapchain->get_current_back_buffer();
  auto back_buffer_desc = device->get_resource_desc(back_buffer_resource);
  if (back_buffer_desc.texture.format != reshade::api::format::r16g16b16a16_float
      && back_buffer_desc.texture.format != reshade::api::format::r16g16b16a16_typeless) return;

  {
    const reshade::api::resource resources[2] = {back_buffer_resource, data->final_texture};
    const reshade::api::resource_usage state_old[2] = {reshade::api::resource_usage::render_target, reshade::api::resource_usage::shader_resource};
    const reshade::api::resource_usage state_new[2] = {reshade::api::resource_usage::copy_source, reshade::api::resource_usage::copy_dest};

    cmd_list->barrier(2, resources, state_old, state_new);
    cmd_list->copy_texture_region(back_buffer_resource, 0, nullptr, data->final_texture, 0, nullptr);
    cmd_list->barrier(2, resources, state_new, state_old);
  }

  cmd_list->bind_pipeline(reshade::api::pipeline_stage::all_graphics, data->final_pipeline);

  reshade::api::render_pass_render_target_desc render_target = {};
  render_target.view = data->swapchain_rtvs.at(swapchain->get_current_back_buffer_index());
  cmd_list->begin_render_pass(1, &render_target, nullptr);

  cmd_list->push_descriptors(reshade::api::shader_stage::all_graphics, PIPELINE_LAYOUT, 0, reshade::api::descriptor_table_update{{}, 0, 0, 1, reshade::api::descriptor_type::texture_shader_resource_view, &data->final_texture_view});
  cmd_list->push_descriptors(reshade::api::shader_stage::all_graphics, PIPELINE_LAYOUT, 0, reshade::api::descriptor_table_update{{}, 0, 0, 1, reshade::api::descriptor_type::sampler, &data->final_texture_sampler});
  cmd_list->push_constants(reshade::api::shader_stage::all_graphics, data->final_layout, 0, 0, sizeof(shader_injection) / 4, &shader_injection);

  const reshade::api::viewport viewport = {
      0.0f, 0.0f,
      static_cast<float>(back_buffer_desc.texture.width),
      static_cast<float>(back_buffer_desc.texture.height),
      0.0f, 1.0f};
  cmd_list->bind_viewports(0, 1, &viewport);

  cmd_list->draw(3, 1, 0, 0);
  cmd_list->end_render_pass();
}

extern "C" __declspec(dllexport) constexpr const char* NAME = "RenoDX";
extern "C" __declspec(dllexport) constexpr const char* DESCRIPTION = "RenoDX for Final Fantasy XIV Online";

BOOL APIENTRY DllMain(HMODULE h_module, DWORD fdw_reason, LPVOID lpv_reserved) {
  switch (fdw_reason) {
    case DLL_PROCESS_ATTACH:
      if (!reshade::register_addon(h_module)) return FALSE;
      addon_module = h_module;

      if (!initialized) {
        menu::Configure(&settings);
        menu::draw_info = &DrawInfo;
        renodx::mods::shader::force_pipeline_cloning = true;
        renodx::mods::shader::expected_constant_buffer_space = 50;
        renodx::mods::shader::expected_constant_buffer_index = 13;
        renodx::mods::shader::allow_multiple_push_constants = true;

        // Output mode is read once at startup (swap chain format can't change live).
        renodx::utils::settings::LoadSetting(renodx::utils::settings::global_name, output_mode_setting);
        active_output_mode = output_mode_setting->GetValue();
        use_hdr10 = active_output_mode >= 0.5f;
        shader_injection.swap_chain_output_preset = use_hdr10 ? 1.f : 2.f;

        renodx::mods::swapchain::SetUseHDR10(use_hdr10);
        renodx::mods::swapchain::use_resize_buffer = false;
        if (use_hdr10) {
          // HDR10 (PQ, BT.2020) through the swap chain proxy.
          renodx::mods::swapchain::use_resource_cloning = true;
          renodx::mods::swapchain::expected_constant_buffer_index = 13;
          renodx::mods::swapchain::expected_constant_buffer_space = 50;
          renodx::mods::swapchain::swap_chain_proxy_shaders = {
              {
                  reshade::api::device_api::d3d11,
                  {
                      .vertex_shader = __swap_chain_proxy_vertex_shader_dx11,
                      .pixel_shader = __swap_chain_proxy_pixel_shader_dx11,
                  },
              },
          };
        }

        // Back buffer sized RGBA8/BGRA8 render targets (UI, final composition)
        renodx::mods::swapchain::resource_upgrade_infos.push_back({
            .old_format = reshade::api::format::r8g8b8a8_unorm,
            .new_format = reshade::api::format::r16g16b16a16_float,
            .use_resource_view_cloning = use_hdr10,
            .usage_include = reshade::api::resource_usage::render_target,
        });
        renodx::mods::swapchain::resource_upgrade_infos.push_back({
            .old_format = reshade::api::format::b8g8r8a8_unorm,
            .new_format = reshade::api::format::r16g16b16a16_float,
            .use_resource_view_cloning = use_hdr10,
            .usage_include = reshade::api::resource_usage::render_target,
        });

        initialized = true;
      }

      break;
    case DLL_PROCESS_DETACH:
      reshade::unregister_addon(h_module);
      break;
  }

  // ApplyDerivedSettings after the values are written: on load, on preset changes (settings::Use)
  // and on changes and resets in the menu (on_change_value, on_change runs before the write).
  renodx::utils::settings::Use(fdw_reason, &settings, &OnPresetOff, &OnPresetChanged);
  menu::Use(fdw_reason);
  if (fdw_reason == DLL_PROCESS_ATTACH && remember_preset != 0.f) {
    int selected_preset = 1;
    reshade::get_config_value(nullptr, renodx::utils::settings::global_name.c_str(), "SelectedPreset", selected_preset);
    renodx::utils::settings::preset_index = std::clamp(selected_preset, 0, 3);
    if (renodx::utils::settings::preset_index == 0) {
      OnPresetOff();
    } else if (renodx::utils::settings::preset_index != 1) {
      renodx::utils::settings::LoadSettings(renodx::utils::settings::GetCurrentPresetName());
    }
  } else if (fdw_reason == DLL_PROCESS_ATTACH) {
    // Off: the game starts on preset 1; stored as well, so turning the option on later doesn't
    // bring back a preset from an older session.
    reshade::set_config_value(nullptr, renodx::utils::settings::global_name.c_str(), "SelectedPreset",
                              renodx::utils::settings::preset_index);
  }
  if (fdw_reason == DLL_PROCESS_ATTACH) {
    ApplyDerivedSettings();
    for (size_t preset = 0; preset < preset_hotkeys.size(); ++preset) {
      reshade::get_config_value(nullptr, renodx::utils::settings::global_name.c_str(),
                                ("PresetHotkey" + std::to_string(preset)).c_str(), preset_hotkeys[preset]);
    }
    reshade::register_event<reshade::addon_event::reshade_present>(OnReShadePresent);
    reshade::register_event<reshade::addon_event::reshade_overlay>(OnReShadeOverlay);
  } else if (fdw_reason == DLL_PROCESS_DETACH) {
    reshade::unregister_event<reshade::addon_event::reshade_present>(OnReShadePresent);
    reshade::unregister_event<reshade::addon_event::reshade_overlay>(OnReShadeOverlay);
  }
  renodx::mods::swapchain::Use(fdw_reason, &shader_injection);

  if (fdw_reason == DLL_PROCESS_ATTACH) {
    reshade::register_event<reshade::addon_event::present>(OnPresentAlways);
  } else if (fdw_reason == DLL_PROCESS_DETACH) {
    reshade::unregister_event<reshade::addon_event::present>(OnPresentAlways);
  }

  if (!use_hdr10) {
    if (fdw_reason == DLL_PROCESS_ATTACH) {
      reshade::register_event<reshade::addon_event::init_device>(OnInitDevice);
      reshade::register_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      reshade::register_event<reshade::addon_event::init_swapchain>(OnInitSwapchain);
      reshade::register_event<reshade::addon_event::destroy_swapchain>(OnDestroySwapchain);
      reshade::register_event<reshade::addon_event::present>(OnPresent);
    } else if (fdw_reason == DLL_PROCESS_DETACH) {
      reshade::unregister_event<reshade::addon_event::init_device>(OnInitDevice);
      reshade::unregister_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      reshade::unregister_event<reshade::addon_event::init_swapchain>(OnInitSwapchain);
      reshade::unregister_event<reshade::addon_event::destroy_swapchain>(OnDestroySwapchain);
      reshade::unregister_event<reshade::addon_event::present>(OnPresent);
    }
  }
  if (fdw_reason == DLL_PROCESS_ATTACH) {
    for (const auto& [crc32, code] : point_lights::kShaders) {
      custom_shaders[crc32] = renodx::mods::shader::CustomShader{
          .crc32 = crc32,
          .code = code,
          .on_replace = &OnPointLightReplace,
          .on_draw = &OnPointLightDraw,
      };
    }
    for (const auto& sun : point_lights::kSuns) {
      custom_shaders[sun.crc32] = renodx::mods::shader::CustomShader{
          .crc32 = sun.crc32,
          .code = sun.code,
          .on_draw = (sun.gbuffer1_slot == 3u ? &OnSunLightDraw<3u> : &OnSunLightDraw<5u>),
      };
    }
    // Lamp shadow and occlusion volume masks multiply in the AO; with the sky occlusion they read the
    // AO without it (y), like the generated lights.
    for (const auto& [crc32, code] : ao_masks::kShaders) {
      custom_shaders[crc32] = renodx::mods::shader::CustomShader{
          .crc32 = crc32,
          .code = code,
          .on_replace = [](reshade::api::command_list*) { return sky_occlusion::Enabled(); },
      };
    }
    for (const auto& [crc32, code] : irises::kShaders) {
      custom_shaders[crc32] = renodx::mods::shader::CustomShader{
          .crc32 = crc32,
          .code = code,
          .on_replace = [](reshade::api::command_list*) { return pupils::Enabled(); },
      };
    }
    reshade::register_event<reshade::addon_event::destroy_resource_view>(OnDestroyResourceViewLights);
  } else if (fdw_reason == DLL_PROCESS_DETACH) {
    reshade::unregister_event<reshade::addon_event::destroy_resource_view>(OnDestroyResourceViewLights);
  }
  renodx::mods::shader::Use(fdw_reason, custom_shaders, &shader_injection);
  ao_full::Use(fdw_reason, &shader_injection);
  composite::Use(fdw_reason);
  fog::Use(fdw_reason, &shader_injection);
  scene_color::Use(fdw_reason, &shader_injection);
  previous_positions::Use(fdw_reason, &shader_injection);
  gi::Use(fdw_reason, &shader_injection);
  ssr::Use(fdw_reason, &shader_injection);
  motion_blur::Use(fdw_reason, &shader_injection);
  sky_occlusion::Use(fdw_reason, &shader_injection);
  bloom::Use(fdw_reason, &shader_injection);
  pupils::Use(fdw_reason, &shader_injection);
  renodx::utils::random::Use(fdw_reason, {&shader_injection.custom_random});

  if (fdw_reason == DLL_PROCESS_ATTACH) {
    reshade::register_event<reshade::addon_event::destroy_resource>(OnDestroyResource);
    reshade::register_event<reshade::addon_event::destroy_device>(OnDestroyDeviceAoDebug);
    reshade::register_event<reshade::addon_event::draw_indexed>(OnDrawIndexedLetterbox);
  } else if (fdw_reason == DLL_PROCESS_DETACH) {
    reshade::unregister_event<reshade::addon_event::destroy_resource>(OnDestroyResource);
    reshade::unregister_event<reshade::addon_event::destroy_device>(OnDestroyDeviceAoDebug);
    reshade::unregister_event<reshade::addon_event::draw_indexed>(OnDrawIndexedLetterbox);
  }

  return TRUE;
}
