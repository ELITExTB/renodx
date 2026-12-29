/*
 * Saves the D3D11 pipeline state that the mod's passes change (scene_finish.hpp, and the GI / SSR
 * passes before the background composite in addon.cpp) and puts it back afterwards, directly on the
 * device context. The game caches its bound state and does not rebind what it thinks is
 * still bound (the vignette mask after the scene copy inherits the blend state), so anything the
 * passes leave behind leaks into the game's later draws. Constant buffers keep their D3D11.1 offsets
 * (the 11.0 setters would reset them).
 */

#pragma once

#include <d3d11_1.h>

#include <array>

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
