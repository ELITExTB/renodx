/*
 * Copies a part of one of the game's constant buffers on the GPU, for passes or readbacks that need it later.
 */

#pragma once

#include <d3d11_1.h>
#include <wrl/client.h>

enum class ConstantStage { PIXEL, COMPUTE };

// Also a buffer bound with an offset (D3D11.1). The target can't be a constant buffer, those take no partial copies
// everywhere. False: not bound, or the shader sees less of it than that.
template <ConstantStage STAGE = ConstantStage::PIXEL>
bool CopyConstants(ID3D11DeviceContext* context, UINT slot, UINT offset, UINT size, ID3D11Buffer* target,
                   UINT target_offset) {
  Microsoft::WRL::ComPtr<ID3D11Buffer> source;
  UINT first_constant = 0u;
  UINT num_constants = 0u;
  Microsoft::WRL::ComPtr<ID3D11DeviceContext1> context1;
  context->QueryInterface(IID_PPV_ARGS(&context1));
  if constexpr (STAGE == ConstantStage::COMPUTE) {
    if (context1 != nullptr) {
      context1->CSGetConstantBuffers1(slot, 1u, &source, &first_constant, &num_constants);
    } else {
      context->CSGetConstantBuffers(slot, 1u, &source);
    }
  } else {
    if (context1 != nullptr) {
      context1->PSGetConstantBuffers1(slot, 1u, &source, &first_constant, &num_constants);
    } else {
      context->PSGetConstantBuffers(slot, 1u, &source);
    }
  }
  if (source == nullptr) return false;
  D3D11_BUFFER_DESC desc;
  source->GetDesc(&desc);
  const UINT begin = first_constant * 16u + offset;
  if (begin + size > desc.ByteWidth || (num_constants != 0u && offset + size > num_constants * 16u)) return false;
  const D3D11_BOX box = {.left = begin, .top = 0u, .front = 0u, .right = begin + size, .bottom = 1u, .back = 1u};
  context->CopySubresourceRegion(target, 0u, target_offset, 0u, 0u, source.Get(), 0u, &box);
  return true;
}
