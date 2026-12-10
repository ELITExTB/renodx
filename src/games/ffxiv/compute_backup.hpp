/*
 * Compute stage state around the mod's passes before the background composite (gi.hpp, ssr.hpp):
 * saves the game's CS shader, constant buffers b0/b1, SRVs t0-t7 and UAVs u0-u7, binds the
 * composite's constant buffers (g_CommonParameter, g_CameraParameter) to b0/b1 for the passes and
 * puts everything back on destruction. The game caches its bindings and doesn't rebind what it
 * thinks is still bound.
 */

#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <array>

#include <include/reshade.hpp>

#include "./ao_full.hpp"

class ComputeBackup {
 public:
  ComputeBackup(reshade::api::command_list* cmd_list, const std::array<ID3D11Buffer*, 2>& composite_constants)
      : cmd_list_(cmd_list), context_(reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native())) {
    context_->CSGetConstantBuffers(0u, static_cast<UINT>(constants_.size()), constants_.data());
    instance_count_ = static_cast<UINT>(instances_.size());
    context_->CSGetShader(&shader_, instances_.data(), &instance_count_);
    context_->CSGetShaderResources(0u, static_cast<UINT>(srvs_.size()), srvs_.data());
    uavs_ = ao_full::SaveUavs(cmd_list_);
    context_->CSSetConstantBuffers(0u, static_cast<UINT>(composite_constants.size()), composite_constants.data());
  }

  ComputeBackup(const ComputeBackup&) = delete;
  ComputeBackup& operator=(const ComputeBackup&) = delete;

  ~ComputeBackup() {
    ao_full::RestoreUavs(cmd_list_, uavs_);
    context_->CSSetConstantBuffers(0u, static_cast<UINT>(constants_.size()), constants_.data());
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
  }

 private:
  reshade::api::command_list* cmd_list_;
  ID3D11DeviceContext* context_;
  std::array<ID3D11Buffer*, 2> constants_ = {};
  Microsoft::WRL::ComPtr<ID3D11ComputeShader> shader_;
  std::array<ID3D11ClassInstance*, 256> instances_ = {};
  UINT instance_count_ = 0u;
  std::array<ID3D11ShaderResourceView*, 8> srvs_ = {};
  ao_full::SavedUavs uavs_;
};
