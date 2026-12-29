/*
 * Bloom pyramid for FFXIV.
 *
 * The game's bloom: bright pass 0xD31DE90F (half res scene -> quarter res, gamma 2.0 encoded) ->
 * blur 0xBF06786C -> downsample 0xB0CE42B9 -> blur 0xBF06786C, 0x5E42F039 x2 (eighth res) ->
 * merge 0x1E38C801 (quarter res) -> scale 0x5A8C9B6B (half res) -> composite 0x749A1AA3.
 * Only two levels, blurred in the encoded space, so the glow is short and soft edged.
 *
 * Pyramid mode keeps the game's bright pass (threshold, knee) and merge (strength, saturation,
 * the game's weights) and replaces the levels in between: behind the bright pass, six levels
 * down (13 tap) and back up (tent, blended by the radius setting), written at the bright pass
 * resolution (levels only, the unblurred bright pass is not part of the glow). Like the game's
 * blur it works on the encoded (sqrt) values: blurred in linear light thin lights came out several
 * times brighter, by a factor that depends on the scene. The merge samples the result at t20.
 *
 * Glare mode (concept by Melchior, Dec 2026): the same pyramid, its levels blended with fixed per
 * level weights (a narrow core and a long veil, the radius moving between them), plus star streaks
 * (3 axes, 6 rays) at the bright pass resolution from mostly its brightest sources (soft
 * threshold), added in the last pass. All in the sqrt encoding like Pyramid: in linear light
 * large bright areas such as neon walls washed over the whole screen, and the streaks' strength
 * varied about 100x between scenes. Per pass parameters go through the shader data's
 * custom_pass_0..3.
 *
 * Convolution mode (concept by Melchior, Dec 2026, bloom_fft.hlsli): Glare's pyramid, plus a star
 * (Glare's six rays as smooth lines, and a faint colored ring) convolved with the bright pass's
 * brightest sources by FFT on a 1024 x 512 grid. The kernel's spectrum is built only when the
 * bright pass size or Glare Length changes; per frame three passes (rows, columns with the
 * multiplication, rows back). Glare 0 skips the FFT. Its 36 MB exist only in this mode.
 */

#pragma once

#include <Windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

#include <include/reshade.hpp>

#include <embed/shaders.h>

#include "../../../utils/state.hpp"
#include "../ao/ao_full.hpp"
#include "../core/compute_backup.hpp"
#include "../shared.h"

namespace bloom {

struct State {
  reshade::api::device* device = nullptr;  // owner of the pipelines, see ao_full::State
  reshade::api::pipeline downsample = {0u};
  reshade::api::pipeline upsample = {0u};
  reshade::api::pipeline upsample_final = {0u};
  // Glare mode.
  reshade::api::pipeline upsample_glare = {0u};
  reshade::api::pipeline glare_combine = {0u};
  reshade::api::pipeline streak = {0u};
  // Convolution mode.
  reshade::api::pipeline upsample_convolution = {0u};
  reshade::api::pipeline fft_kernel = {0u};
  reshade::api::pipeline fft_rows = {0u};
  reshade::api::pipeline fft_columns = {0u};
  reshade::api::pipeline fft_rows_inverse = {0u};
  reshade::api::sampler linear_clamp = {0u};

  // The bright pass render target (the game's) and the mod's view of it.
  reshade::api::resource source = {0u};
  reshade::api::resource_view source_srv = {0u};

  // Own textures: levels down from half the bright pass resolution, the same levels on the way
  // up (the coarsest one is only in `down`), and the result at the bright pass resolution.
  uint32_t width = 0u;
  uint32_t height = 0u;
  ao_full::Pyramid down;
  ao_full::Pyramid up;
  ao_full::Texture result;
  // Glare mode, at the bright pass resolution: the streaks of both directions (ping-pong between the
  // stages of an axis) and the sum of the axes (ping-pong between the axes).
  std::array<ao_full::Texture, 2> streak_positive;
  std::array<ao_full::Texture, 2> streak_negative;
  std::array<ao_full::Texture, 2> streak_sum;
  // Convolution mode, on the FFT grid: R, G and B spectra (ping-pong between the rows and the
  // columns; spectrum_rg[1] also holds the kernel while it is built), the kernel's spectrum
  // (real), and the convolved stars.
  std::array<ao_full::Texture, 2> spectrum_rg;
  std::array<ao_full::Texture, 2> spectrum_b;
  ao_full::Texture kernel_spectrum;
  ao_full::Texture stars;
  // What kernel_spectrum was built for (bright pass size, Glare Length); width 0 = not built.
  uint32_t kernel_width = 0u;
  uint32_t kernel_height = 0u;
  float kernel_length = 0.f;

  bool result_ready = false;
};

inline State state;
inline ShaderInjectData* injection = nullptr;

inline constexpr uint32_t kSamplerSlot = 15u;

inline bool Enabled() {
  return injection != nullptr && injection->custom_bloom_mode != 0.f;
}

inline void DestroyStreakTextures(reshade::api::device* device) {
  for (auto* textures : {&state.streak_positive, &state.streak_negative, &state.streak_sum}) {
    for (auto& texture : *textures) ao_full::DestroyTexture(device, texture);
  }
}

inline void DestroyFftTextures(reshade::api::device* device) {
  for (auto* textures : {&state.spectrum_rg, &state.spectrum_b}) {
    for (auto& texture : *textures) ao_full::DestroyTexture(device, texture);
  }
  ao_full::DestroyTexture(device, state.kernel_spectrum);
  ao_full::DestroyTexture(device, state.stars);
  state.kernel_width = 0u;
}

inline void DestroyTextures(reshade::api::device* device) {
  ao_full::DestroyPyramid(device, state.down);
  ao_full::DestroyPyramid(device, state.up);
  ao_full::DestroyTexture(device, state.result);
  DestroyStreakTextures(device);
  DestroyFftTextures(device);
  state.width = 0u;
  state.height = 0u;
  state.result_ready = false;
}

inline void ForgetSource(reshade::api::device* device) {
  if (state.source_srv.handle != 0u) device->destroy_resource_view(state.source_srv);
  state.source_srv = {0u};
  state.source = {0u};
}

inline void OnInitDevice(reshade::api::device* device) {
  if (device->get_api() != reshade::api::device_api::d3d11 || state.device != nullptr) return;
  state.device = device;
  state.downsample = ao_full::CreateComputePipeline(device, __bloom_downsample);
  state.upsample = ao_full::CreateComputePipeline(device, __bloom_upsample);
  state.upsample_final = ao_full::CreateComputePipeline(device, __bloom_upsample_final);
  state.upsample_glare = ao_full::CreateComputePipeline(device, __bloom_upsample_glare);
  state.glare_combine = ao_full::CreateComputePipeline(device, __bloom_glare_combine);
  state.streak = ao_full::CreateComputePipeline(device, __bloom_streak);
  state.upsample_convolution = ao_full::CreateComputePipeline(device, __bloom_upsample_convolution);
  state.fft_kernel = ao_full::CreateComputePipeline(device, __bloom_fft_kernel);
  state.fft_rows = ao_full::CreateComputePipeline(device, __bloom_fft_rows);
  state.fft_columns = ao_full::CreateComputePipeline(device, __bloom_fft_columns);
  state.fft_rows_inverse = ao_full::CreateComputePipeline(device, __bloom_fft_rows_inverse);
  device->create_sampler(reshade::api::sampler_desc{}, &state.linear_clamp);  // default: linear, clamp
}

inline void OnDestroyDevice(reshade::api::device* device) {
  if (device != state.device) return;
  DestroyTextures(device);
  ForgetSource(device);
  for (auto* pipeline : {&state.downsample, &state.upsample, &state.upsample_final, &state.upsample_glare, &state.glare_combine,
                         &state.streak, &state.upsample_convolution, &state.fft_kernel, &state.fft_rows, &state.fft_columns,
                         &state.fft_rows_inverse}) {
    if (pipeline->handle != 0u) device->destroy_pipeline(*pipeline);
  }
  if (state.linear_clamp.handle != 0u) device->destroy_sampler(state.linear_clamp);
  state = {};
}

// Behind the bright pass: its render target is the pyramid's source. Runs the whole pyramid.
inline void OnBrightPassDrawn(reshade::api::command_list* cmd_list) {
  state.result_ready = false;
  if (!Enabled()) {
    // Vanilla / preset Off: free the pyramid and the Glare / Convolution textures (up to ~40 MB).
    if (state.width != 0u && cmd_list->get_device() == state.device) {
      DestroyTextures(state.device);
    }
    return;
  }
  if (state.downsample.handle == 0u || state.upsample.handle == 0u
      || state.upsample_final.handle == 0u || state.linear_clamp.handle == 0u
      || ao_full::state.constants_layout.handle == 0u) {
    return;
  }
  const bool glare = injection->custom_bloom_mode == 2.f;
  const bool convolution = injection->custom_bloom_mode == 3.f;
  if (glare && (state.upsample_glare.handle == 0u || state.glare_combine.handle == 0u || state.streak.handle == 0u)) {
    return;
  }
  if (convolution
      && (state.upsample_glare.handle == 0u || state.upsample_convolution.handle == 0u || state.fft_kernel.handle == 0u
          || state.fft_rows.handle == 0u || state.fft_columns.handle == 0u || state.fft_rows_inverse.handle == 0u)) {
    return;
  }

  auto* device = cmd_list->get_device();
  if (device != state.device) return;
  auto render_target = renodx::utils::state::GetRenderTarget(cmd_list, 0u);
  if (render_target.handle == 0u) return;
  auto source = device->get_resource_from_view(render_target);
  if (source.handle == 0u) return;
  auto source_desc = device->get_resource_desc(source);
  if (source.handle != state.source.handle) {
    ForgetSource(device);
    if (!device->create_resource_view(source, reshade::api::resource_usage::shader_resource,
                                      reshade::api::resource_view_desc(reshade::api::format_to_default_typed(source_desc.texture.format)), &state.source_srv)) {
      state.source_srv = {0u};
      return;
    }
    state.source = source;
  }

  const uint32_t width = source_desc.texture.width;
  const uint32_t height = source_desc.texture.height;
  const uint32_t level_width = std::max(width / 2u, 1u);
  const uint32_t level_height = std::max(height / 2u, 1u);
  if (width != state.width || height != state.height || state.result.resource.handle == 0u) {
    DestroyTextures(device);
    const auto format = reshade::api::format::r16g16b16a16_float;
    if (!ao_full::CreatePyramid(device, level_width, level_height, format, state.down)
        || !ao_full::CreatePyramid(device, level_width, level_height, format, state.up)
        || !ao_full::CreateTexture(device, width, height, format, state.result)) {
      DestroyTextures(device);
      return;
    }
    state.width = width;
    state.height = height;
  }
  if (glare && state.streak_sum[1].resource.handle == 0u) {
    const auto format = reshade::api::format::r16g16b16a16_float;
    for (auto* textures : {&state.streak_positive, &state.streak_negative, &state.streak_sum}) {
      for (auto& texture : *textures) {
        if (!ao_full::CreateTexture(device, width, height, format, texture)) {
          DestroyStreakTextures(device);
          return;
        }
      }
    }
  } else if (!glare && state.streak_sum[1].resource.handle != 0u) {
    DestroyStreakTextures(device);  // only Glare needs them
  }
  if (convolution && state.stars.resource.handle == 0u) {
    const bool created = ao_full::CreateTexture(device, BLOOM_FFT_WIDTH, BLOOM_FFT_HEIGHT, reshade::api::format::r32g32b32a32_float, state.spectrum_rg[0])
                         && ao_full::CreateTexture(device, BLOOM_FFT_WIDTH, BLOOM_FFT_HEIGHT, reshade::api::format::r32g32b32a32_float, state.spectrum_rg[1])
                         && ao_full::CreateTexture(device, BLOOM_FFT_WIDTH, BLOOM_FFT_HEIGHT, reshade::api::format::r32g32_float, state.spectrum_b[0])
                         && ao_full::CreateTexture(device, BLOOM_FFT_WIDTH, BLOOM_FFT_HEIGHT, reshade::api::format::r32g32_float, state.spectrum_b[1])
                         && ao_full::CreateTexture(device, BLOOM_FFT_WIDTH, BLOOM_FFT_HEIGHT, reshade::api::format::r32g32b32a32_float, state.kernel_spectrum)
                         && ao_full::CreateTexture(device, BLOOM_FFT_WIDTH, BLOOM_FFT_HEIGHT, reshade::api::format::r16g16b16a16_float, state.stars);
    if (!created) {
      DestroyFftTextures(device);
      return;
    }
  } else if (!convolution && state.stars.resource.handle != 0u) {
    DestroyFftTextures(device);  // only Convolution needs them
  }

  // The render target is still bound: unbind it, D3D11 drops an SRV bind of a bound target.
  cmd_list->bind_render_targets_and_depth_stencil(0, nullptr);
  const ComputeBackup compute_backup(cmd_list);  // the game's bindings back at the end
  cmd_list->push_descriptors(
      reshade::api::shader_stage::compute, reshade::api::pipeline_layout{0u}, 0,
      reshade::api::descriptor_table_update{{}, kSamplerSlot, 0, 1, reshade::api::descriptor_type::sampler,
                                            &state.linear_clamp});

  auto level_size = [](uint32_t size, uint32_t level) { return std::max(size >> level, 1u); };

  for (uint32_t level = 0; level < ao_full::kPyramidMips; ++level) {
    // UAV first: D3D11 drops an SRV bind of a subresource still bound as UAV.
    ao_full::PushUavs(cmd_list, 0, {state.down.mip_uav[level]});
    ao_full::PushSrvs(cmd_list, 20, {(level == 0u ? state.source_srv : state.down.mip_srv[level - 1u])});
    ao_full::Dispatch(cmd_list, state.downsample, level_size(level_width, level), level_size(level_height, level));
  }

  for (uint32_t level = ao_full::kPyramidMips - 1u; level-- > 0u;) {
    const auto coarser = (level == ao_full::kPyramidMips - 2u ? state.down.mip_srv[level + 1u] : state.up.mip_srv[level + 1u]);
    ao_full::PushUavs(cmd_list, 0, {state.up.mip_uav[level]});
    ao_full::PushSrvs(cmd_list, 20, {coarser, state.down.mip_srv[level]});
    injection->custom_pass_0 = static_cast<float>(level);
    ao_full::Dispatch(cmd_list, ((glare || convolution) ? state.upsample_glare : state.upsample),
                      level_size(level_width, level), level_size(level_height, level));
  }

  if (glare) {
    // Star streaks at the bright pass resolution: 3 axes (6 rays), tilted off the horizontal (looks less
    // like a crosshair), each in 3 stages (tap distance 1, 4, 16).
    static constexpr std::array<float, 3> kAxisDegrees = {15.f, 75.f, 135.f};
    static constexpr std::array<float, 3> kTapDistances = {1.f, 4.f, 16.f};
    uint32_t sum = 0u;  // streak_sum[sum] holds the axes so far (none for the first)
    for (size_t axis = 0; axis < kAxisDegrees.size(); ++axis) {
      const float radians = kAxisDegrees[axis] * 3.14159265f / 180.f;
      injection->custom_pass_0 = std::cos(radians);
      injection->custom_pass_1 = std::sin(radians);
      for (uint32_t stage = 0; stage < 3u; ++stage) {
        injection->custom_pass_2 = kTapDistances[stage];
        injection->custom_pass_3 = static_cast<float>(stage);
        // UAVs first: D3D11 drops an SRV bind of a resource still bound as UAV.
        if (stage == 0u) {
          ao_full::PushUavs(cmd_list, 0, {state.streak_positive[0].uav, state.streak_negative[0].uav});
          ao_full::PushSrvs(cmd_list, 20, {state.source_srv, state.source_srv, {0u}});
        } else if (stage == 1u) {
          ao_full::PushUavs(cmd_list, 0, {state.streak_positive[1].uav, state.streak_negative[1].uav});
          ao_full::PushSrvs(cmd_list, 20, {state.streak_positive[0].srv, state.streak_negative[0].srv, {0u}});
        } else {
          ao_full::PushUavs(cmd_list, 0, {state.streak_sum[sum ^ 1u].uav, {0u}});
          ao_full::PushSrvs(cmd_list, 20, {state.streak_positive[1].srv, state.streak_negative[1].srv,
                                           (axis == 0u ? reshade::api::resource_view{0u} : state.streak_sum[sum].srv)});
        }
        ao_full::Dispatch(cmd_list, state.streak, width, height);
      }
      sum ^= 1u;
    }
    ao_full::PushUavs(cmd_list, 0, {state.result.uav, {0u}});
    ao_full::PushSrvs(cmd_list, 20, {state.up.mip_srv[0], state.streak_sum[sum].srv, {0u}});
    ao_full::Dispatch(cmd_list, state.glare_combine, width, height);
  } else if (convolution) {
    const bool stars = injection->custom_bloom_glare > 0.f;
    if (stars) {
      // FFT passes: one thread group per row (1024 wide) or column (512 high), see bloom_fft.hlsli.
      auto transform = [&](reshade::api::pipeline pipeline, bool rows) {
        ao_full::Dispatch(cmd_list, pipeline, (rows ? 1u : BLOOM_FFT_WIDTH), (rows ? BLOOM_FFT_HEIGHT : 1u), 1u);
      };
      if (state.kernel_width != width || state.kernel_height != height || state.kernel_length != injection->custom_bloom_glare_length) {
        // Kernel in bright pass texels per grid texel (bloom_fft_kernel), then its spectrum. The
        // kernel goes to spectrum_rg[1] (RGBA32F, free until the image's column pass): in the RGBA16F
        // stars texture most of its values were FP16 subnormals.
        injection->custom_pass_0 = static_cast<float>(width) / static_cast<float>(BLOOM_FFT_ACTIVE_WIDTH);
        injection->custom_pass_1 = static_cast<float>(height) / static_cast<float>(BLOOM_FFT_ACTIVE_HEIGHT);
        ao_full::PushUavs(cmd_list, 0, {state.spectrum_rg[1].uav, {0u}});
        ao_full::PushSrvs(cmd_list, 20, {{0u}, {0u}, {0u}});
        ao_full::Dispatch(cmd_list, state.fft_kernel, BLOOM_FFT_WIDTH, BLOOM_FFT_HEIGHT);
        injection->custom_pass_2 = 1.f;  // kernel
        ao_full::PushUavs(cmd_list, 0, {state.spectrum_rg[0].uav, state.spectrum_b[0].uav});
        ao_full::PushSrvs(cmd_list, 20, {state.spectrum_rg[1].srv, {0u}, {0u}});
        transform(state.fft_rows, true);
        ao_full::PushUavs(cmd_list, 0, {state.kernel_spectrum.uav, {0u}});
        ao_full::PushSrvs(cmd_list, 20, {state.spectrum_rg[0].srv, state.spectrum_b[0].srv, {0u}});
        transform(state.fft_columns, false);
        ao_full::PushSrvs(cmd_list, 20, {{0u}, {0u}, {0u}});  // the image's rows write spectrum_rg[0] / b[0] next
        state.kernel_width = width;
        state.kernel_height = height;
        state.kernel_length = injection->custom_bloom_glare_length;
      }
      injection->custom_pass_2 = 0.f;  // image
      ao_full::PushUavs(cmd_list, 0, {state.spectrum_rg[0].uav, state.spectrum_b[0].uav});
      ao_full::PushSrvs(cmd_list, 20, {state.source_srv, {0u}, {0u}});
      transform(state.fft_rows, true);
      ao_full::PushUavs(cmd_list, 0, {state.spectrum_rg[1].uav, state.spectrum_b[1].uav});
      ao_full::PushSrvs(cmd_list, 20, {state.spectrum_rg[0].srv, state.spectrum_b[0].srv, state.kernel_spectrum.srv});
      transform(state.fft_columns, false);
      ao_full::PushUavs(cmd_list, 0, {state.stars.uav, {0u}});
      ao_full::PushSrvs(cmd_list, 20, {state.spectrum_rg[1].srv, state.spectrum_b[1].srv, {0u}});
      transform(state.fft_rows_inverse, true);
    }
    ao_full::PushUavs(cmd_list, 0, {state.result.uav, {0u}});
    ao_full::PushSrvs(cmd_list, 20, {state.up.mip_srv[0], (stars ? state.stars.srv : reshade::api::resource_view{0u}), {0u}});
    ao_full::Dispatch(cmd_list, state.upsample_convolution, width, height);
  } else {
    ao_full::PushUavs(cmd_list, 0, {state.result.uav});
    ao_full::PushSrvs(cmd_list, 20, {state.up.mip_srv[0]});
    ao_full::Dispatch(cmd_list, state.upsample_final, width, height);
  }

  ao_full::PushSrvs(cmd_list, 20, {{0u}, {0u}, {0u}});  // t20-t22
  injection->custom_pass_0 = 0.f;
  injection->custom_pass_1 = 0.f;
  injection->custom_pass_2 = 0.f;
  injection->custom_pass_3 = 0.f;
  state.result_ready = true;
}

inline void PushMergeView(reshade::api::command_list* cmd_list, reshade::api::resource_view view) {
  cmd_list->push_descriptors(
      reshade::api::shader_stage::pixel, reshade::api::pipeline_layout{0u}, 0,
      reshade::api::descriptor_table_update{{}, 20, 0, 1, reshade::api::descriptor_type::texture_shader_resource_view, &view});
}

// Before the merge: t20 is the pyramid's result, or null (the shader then uses the game's levels).
inline bool OnMergeDraw(reshade::api::command_list* cmd_list) {
  PushMergeView(cmd_list, (Enabled() && state.result_ready ? state.result.srv : reshade::api::resource_view{0u}));
  return true;
}

// Behind the merge: unbinds the result, the next frame writes it as a compute UAV.
inline void OnMergeDrawn(reshade::api::command_list* cmd_list) {
  PushMergeView(cmd_list, {0u});
}

inline void OnPresent(reshade::api::command_queue*, reshade::api::swapchain*, const reshade::api::rect*,
                      const reshade::api::rect*, uint32_t, const reshade::api::rect*) {
  state.result_ready = false;
}

inline void OnDestroyResource(reshade::api::device* device, reshade::api::resource resource) {
  if (resource.handle != 0u && resource.handle == state.source.handle) ForgetSource(device);
}

inline void Use(DWORD fdw_reason, ShaderInjectData* data) {
  switch (fdw_reason) {
    case DLL_PROCESS_ATTACH:
      injection = data;
      reshade::register_event<reshade::addon_event::init_device>(OnInitDevice);
      reshade::register_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      reshade::register_event<reshade::addon_event::present>(OnPresent);
      reshade::register_event<reshade::addon_event::destroy_resource>(OnDestroyResource);
      break;
    case DLL_PROCESS_DETACH:
      reshade::unregister_event<reshade::addon_event::init_device>(OnInitDevice);
      reshade::unregister_event<reshade::addon_event::destroy_device>(OnDestroyDevice);
      reshade::unregister_event<reshade::addon_event::present>(OnPresent);
      reshade::unregister_event<reshade::addon_event::destroy_resource>(OnDestroyResource);
      break;
  }
}

}  // namespace bloom
