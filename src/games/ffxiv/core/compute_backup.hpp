/*
 * Compute stage state around the mod's compute passes (all modules): saves the game's CS shader,
 * all constant buffers (with their D3D11.1 offsets), SRVs t0-t7 and UAVs u0-u7 straight from the
 * device context and puts everything back on destruction. The game caches its bindings and doesn't
 * rebind what it thinks is still bound. The 11.0 setters would reset the constant buffer offsets,
 * so the 11.1 ones are used where the context has them. Samplers are not saved (the passes that set
 * one use a slot the game's compute shaders don't).
 *
 * Passes behind a game compute pass (AO, velocity, bloom) read the game's constants, which stay
 * bound. Passes before the background composite (gi.hpp, ssr.hpp) bind the composite's constants
 * to CS b0/b1 first (BindPixelConstants).
 */

#pragma once

#include <d3d11_1.h>
#include <wrl/client.h>

#include <array>

#include <include/reshade.hpp>

class ComputeBackup {
 public:
  explicit ComputeBackup(reshade::api::command_list* cmd_list)
      : context_(reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native())) {
    context_->QueryInterface(IID_PPV_ARGS(&context1_));
    if (context1_ != nullptr) {
      context1_->CSGetConstantBuffers1(0u, kConstantBuffers, constants_.data(), first_constants_.data(), num_constants_.data());
    } else {
      context_->CSGetConstantBuffers(0u, kConstantBuffers, constants_.data());
    }
    instance_count_ = static_cast<UINT>(instances_.size());
    context_->CSGetShader(&shader_, instances_.data(), &instance_count_);
    context_->CSGetShaderResources(0u, static_cast<UINT>(srvs_.size()), srvs_.data());
    context_->CSGetUnorderedAccessViews(0u, static_cast<UINT>(uavs_.size()), uavs_.data());
  }

  ComputeBackup(const ComputeBackup&) = delete;
  ComputeBackup& operator=(const ComputeBackup&) = delete;

  ~ComputeBackup() {
    context_->CSSetUnorderedAccessViews(0u, static_cast<UINT>(uavs_.size()), uavs_.data(), nullptr);
    if (context1_ != nullptr) {
      context1_->CSSetConstantBuffers1(0u, kConstantBuffers, constants_.data(), first_constants_.data(), num_constants_.data());
    } else {
      context_->CSSetConstantBuffers(0u, kConstantBuffers, constants_.data());
    }
    context_->CSSetShader(shader_.Get(), instances_.data(), instance_count_);
    context_->CSSetShaderResources(0u, static_cast<UINT>(srvs_.size()), srvs_.data());
    // The getters add references.
    for (auto* buffer : constants_) {
      if (buffer != nullptr) buffer->Release();
    }
    for (UINT i = 0u; i < instance_count_; ++i) {
      if (instances_[i] != nullptr) instances_[i]->Release();
    }
    for (auto* view : srvs_) {
      if (view != nullptr) view->Release();
    }
    for (auto* view : uavs_) {
      if (view != nullptr) view->Release();
    }
  }

 private:
  static constexpr UINT kConstantBuffers = D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT;

  ID3D11DeviceContext* context_;
  Microsoft::WRL::ComPtr<ID3D11DeviceContext1> context1_;
  std::array<ID3D11Buffer*, kConstantBuffers> constants_ = {};
  std::array<UINT, kConstantBuffers> first_constants_ = {};
  std::array<UINT, kConstantBuffers> num_constants_ = {};
  Microsoft::WRL::ComPtr<ID3D11ComputeShader> shader_;
  std::array<ID3D11ClassInstance*, 256> instances_ = {};
  UINT instance_count_ = 0u;
  std::array<ID3D11ShaderResourceView*, 8> srvs_ = {};
  std::array<ID3D11UnorderedAccessView*, 8> uavs_ = {};
};

// Up to two of the pixel shader's constant buffers to the same slots of the compute shader (offsets
// included), inside a ComputeBackup (it puts the game's back). The background composite's b0/b1:
// g_CommonParameter, g_CameraParameter.
inline void BindPixelConstants(reshade::api::command_list* cmd_list, UINT slot, UINT count) {
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  Microsoft::WRL::ComPtr<ID3D11DeviceContext1> context1;
  context->QueryInterface(IID_PPV_ARGS(&context1));
  std::array<ID3D11Buffer*, 2> buffers = {};
  std::array<UINT, 2> first_constants = {};
  std::array<UINT, 2> num_constants = {};
  if (context1 != nullptr) {
    context1->PSGetConstantBuffers1(slot, count, buffers.data(), first_constants.data(), num_constants.data());
    context1->CSSetConstantBuffers1(slot, count, buffers.data(), first_constants.data(), num_constants.data());
  } else {
    context->PSGetConstantBuffers(slot, count, buffers.data());
    context->CSSetConstantBuffers(slot, count, buffers.data());
  }
  for (auto* buffer : buffers) {
    if (buffer != nullptr) buffer->Release();
  }
}
