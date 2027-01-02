/*
 * The sky for the water reflections (Water Sky): a cube map around the camera, drawn with the game's own sky and
 * cloud shaders right where the game draws them, so the weather and the time of day are the game's.
 *
 * The sky shaders turn the screen position into a direction with two matrices, the cloud shaders use the view
 * projection matrix of the camera buffer: only these are swapped, for one draw per face. Without the face below,
 * reflections go up. The alpha is 1 everywhere: 0 tells the trace that no sky is bound.
 * The stars come from three draws with a matrix of their own. They only show where they are brighter than the sky, which
 * they read from a texture: here a small copy per face.
 * Moon and sun are not in it (the game places them on the screen, only while they are in view).
 */

#pragma once

#include <d3d11_1.h>
#include <wrl/client.h>

#include <array>
#include <atomic>
#include <span>

#include <include/reshade.hpp>

#include <embed/shaders.h>

#include "../core/compute_backup.hpp"
#include "../core/d3d11_state_backup.hpp"

namespace water_sky {

using Microsoft::WRL::ComPtr;

// Directions in the world: a texel's is forward + right * u + down * v, u and v from -1 to 1.
struct Face {
  std::array<float, 4> right;
  std::array<float, 4> down;
  std::array<float, 4> forward;
};
inline constexpr std::array<Face, 5> FACES = {{
    {.right = {0.f, 0.f, -1.f}, .down = {0.f, -1.f, 0.f}, .forward = {1.f, 0.f, 0.f}},
    {.right = {0.f, 0.f, 1.f}, .down = {0.f, -1.f, 0.f}, .forward = {-1.f, 0.f, 0.f}},
    {.right = {-1.f, 0.f, 0.f}, .down = {0.f, -1.f, 0.f}, .forward = {0.f, 0.f, -1.f}},
    {.right = {1.f, 0.f, 0.f}, .down = {0.f, -1.f, 0.f}, .forward = {0.f, 0.f, 1.f}},
    {.right = {1.f, 0.f, 0.f}, .down = {0.f, 0.f, 1.f}, .forward = {0.f, 1.f, 0.f}},
}};
inline constexpr std::array<UINT, FACES.size()> FACE_SLICES = {0u, 1u, 5u, 4u, 2u};  // in D3D's order of the faces

inline constexpr auto COLOR_ONLY =
    static_cast<UINT8>(D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE);
inline constexpr UINT SIZE = 1024u;
inline constexpr UINT SKY_COLOR_SIZE = 64u;  // the sky without clouds is smooth
inline constexpr UINT CAMERA_BYTES = 160u;  // the game's camera buffer up to the view projection matrix (rows 6..9)
inline constexpr UINT STAR_BYTES = 80u;     // a matrix and a row to spare, or the star shaders' parameters

struct State {
  ID3D11Device* device = nullptr;
  ComPtr<ID3D11ShaderResourceView> srv;
  std::array<ComPtr<ID3D11RenderTargetView>, FACES.size()> targets;
  std::array<ComPtr<ID3D11Buffer>, FACES.size()> sky_matrices;  // screen position to direction
  ComPtr<ID3D11Buffer> identity;
  ComPtr<ID3D11Buffer> faces;
  std::array<ComPtr<ID3D11Buffer>, FACES.size()> cameras;
  std::array<ComPtr<ID3D11RenderTargetView>, FACES.size()> sky_color_targets;
  std::array<ComPtr<ID3D11ShaderResourceView>, FACES.size()> sky_colors;
  std::array<ComPtr<ID3D11Buffer>, FACES.size() + 1u> star_constants;  // a matrix per face, the parameters
  ComPtr<ID3D11Buffer> constants_output;
  ComPtr<ID3D11UnorderedAccessView> constants_uav;
  ComPtr<ID3D11VertexShader> vertex_shader;
  ComPtr<ID3D11ComputeShader> cameras_shader;
  ComPtr<ID3D11ComputeShader> stars_shader;
  ComPtr<ID3D11RasterizerState> rasterizer;
  ComPtr<ID3D11BlendState> blend_sky;
  ComPtr<ID3D11BlendState> blend_clouds;
  ComPtr<ID3D11SamplerState> sampler;

  // This frame
  bool has_sky = false;
  bool has_cameras = false;
  bool has_star_constants = false;
};

inline State state;

// Where the game draws its stars and clouds, from its sky to the first use of the cube map. Every indexed draw asks
// for it, other contexts and threads too: only this one may touch the state.
inline std::atomic<const void*> clouds_context = nullptr;

inline void Drop() {
  state.has_sky = false;
  clouds_context = nullptr;
}

inline bool CreateConstants(const void* data, UINT size, ComPtr<ID3D11Buffer>* buffer) {
  const D3D11_BUFFER_DESC desc = {
      .ByteWidth = size,
      .Usage = (data != nullptr ? D3D11_USAGE_IMMUTABLE : D3D11_USAGE_DEFAULT),
      .BindFlags = D3D11_BIND_CONSTANT_BUFFER,
  };
  const D3D11_SUBRESOURCE_DATA initial = {.pSysMem = data};
  return SUCCEEDED(state.device->CreateBuffer(&desc, (data != nullptr ? &initial : nullptr), buffer->ReleaseAndGetAddressOf()));
}

inline bool CreateCube(ID3D11DeviceContext* context) {
  constexpr auto FORMAT = DXGI_FORMAT_R16G16B16A16_FLOAT;
  const D3D11_TEXTURE2D_DESC desc = {
      .Width = SIZE,
      .Height = SIZE,
      .MipLevels = 0u,
      .ArraySize = 6u,
      .Format = FORMAT,
      .SampleDesc = {.Count = 1u},
      .BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET,
      .MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE | D3D11_RESOURCE_MISC_GENERATE_MIPS,
  };
  ComPtr<ID3D11Texture2D> texture;
  if (FAILED(state.device->CreateTexture2D(&desc, nullptr, &texture))) return false;
  const D3D11_SHADER_RESOURCE_VIEW_DESC view_desc = {
      .Format = FORMAT,
      .ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBE,
      .TextureCube = {.MostDetailedMip = 0u, .MipLevels = static_cast<UINT>(-1)},
  };
  if (FAILED(state.device->CreateShaderResourceView(texture.Get(), &view_desc, &state.srv))) return false;
  for (UINT slice = 0u; slice < desc.ArraySize; ++slice) {
    const D3D11_RENDER_TARGET_VIEW_DESC target_desc = {
        .Format = FORMAT,
        .ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY,
        .Texture2DArray = {.MipSlice = 0u, .FirstArraySlice = slice, .ArraySize = 1u},
    };
    ComPtr<ID3D11RenderTargetView> target;
    if (FAILED(state.device->CreateRenderTargetView(texture.Get(), &target_desc, &target))) return false;
    constexpr std::array<float, 4> BLACK = {0.f, 0.f, 0.f, 1.f};
    context->ClearRenderTargetView(target.Get(), BLACK.data());
    for (size_t i = 0u; i < FACES.size(); ++i) {
      if (FACE_SLICES[i] == slice) {
        state.targets[i] = target;
      }
    }
  }
  return true;
}

inline bool CreateSkyColors() {
  const D3D11_TEXTURE2D_DESC desc = {
      .Width = SKY_COLOR_SIZE,
      .Height = SKY_COLOR_SIZE,
      .MipLevels = 1u,
      .ArraySize = 1u,
      .Format = DXGI_FORMAT_R16G16B16A16_FLOAT,
      .SampleDesc = {.Count = 1u},
      .BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET,
  };
  for (size_t i = 0u; i < FACES.size(); ++i) {
    ComPtr<ID3D11Texture2D> texture;
    if (FAILED(state.device->CreateTexture2D(&desc, nullptr, &texture))
        || FAILED(state.device->CreateShaderResourceView(texture.Get(), nullptr, &state.sky_colors[i]))
        || FAILED(state.device->CreateRenderTargetView(texture.Get(), nullptr, &state.sky_color_targets[i]))) {
      return false;
    }
  }
  return true;
}

inline bool CreateMatrices() {
  using Matrix = std::array<std::array<float, 4>, 4>;
  for (size_t i = 0u; i < FACES.size(); ++i) {
    const auto& face = FACES[i];
    Matrix matrix = {};
    for (size_t axis = 0u; axis < 3u; ++axis) {
      matrix[axis] = {2.f * face.right[axis], 2.f * face.down[axis], 0.f,
                      face.forward[axis] - face.right[axis] - face.down[axis]};
    }
    matrix[3] = {0.f, 0.f, 0.f, 1.f};
    if (!CreateConstants(matrix.data(), sizeof(matrix), &state.sky_matrices[i])
        || !CreateConstants(nullptr, CAMERA_BYTES, &state.cameras[i])) {
      return false;
    }
  }
  for (auto& buffer : state.star_constants) {
    if (!CreateConstants(nullptr, STAR_BYTES, &buffer)) return false;
  }
  constexpr Matrix IDENTITY = {{{1.f, 0.f, 0.f, 0.f}, {0.f, 1.f, 0.f, 0.f}, {0.f, 0.f, 1.f, 0.f}, {0.f, 0.f, 0.f, 1.f}}};
  if (!CreateConstants(IDENTITY.data(), sizeof(IDENTITY), &state.identity)
      || !CreateConstants(FACES.data(), sizeof(FACES), &state.faces)) {
    return false;
  }

  const D3D11_BUFFER_DESC output_desc = {
      .ByteWidth = CAMERA_BYTES * static_cast<UINT>(FACES.size()),
      .Usage = D3D11_USAGE_DEFAULT,
      .BindFlags = D3D11_BIND_UNORDERED_ACCESS,
  };
  if (FAILED(state.device->CreateBuffer(&output_desc, nullptr, &state.constants_output))) return false;
  const D3D11_UNORDERED_ACCESS_VIEW_DESC uav_desc = {
      .Format = DXGI_FORMAT_R32G32B32A32_FLOAT,
      .ViewDimension = D3D11_UAV_DIMENSION_BUFFER,
      .Buffer = {.FirstElement = 0u, .NumElements = output_desc.ByteWidth / 16u},
  };
  return SUCCEEDED(state.device->CreateUnorderedAccessView(state.constants_output.Get(), &uav_desc, &state.constants_uav));
}

inline bool CreatePipeline() {
  const D3D11_RASTERIZER_DESC rasterizer_desc = {
      .FillMode = D3D11_FILL_SOLID,
      .CullMode = D3D11_CULL_NONE,  // a cube's faces are mirrored against the game's view
      .DepthClipEnable = TRUE,
  };
  D3D11_BLEND_DESC blend_desc = {};
  blend_desc.RenderTarget[0] = {
      .BlendEnable = FALSE,
      .SrcBlend = D3D11_BLEND_ONE,  // the cloud shaders multiply their alpha in
      .DestBlend = D3D11_BLEND_INV_SRC_ALPHA,
      .BlendOp = D3D11_BLEND_OP_ADD,
      .SrcBlendAlpha = D3D11_BLEND_ZERO,
      .DestBlendAlpha = D3D11_BLEND_ONE,
      .BlendOpAlpha = D3D11_BLEND_OP_ADD,
      .RenderTargetWriteMask = COLOR_ONLY,
  };
  if (FAILED(state.device->CreateBlendState(&blend_desc, &state.blend_sky))) return false;
  blend_desc.RenderTarget[0].BlendEnable = TRUE;
  const D3D11_SAMPLER_DESC sampler_desc = {
      .Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR,
      .AddressU = D3D11_TEXTURE_ADDRESS_CLAMP,
      .AddressV = D3D11_TEXTURE_ADDRESS_CLAMP,
      .AddressW = D3D11_TEXTURE_ADDRESS_CLAMP,
      .ComparisonFunc = D3D11_COMPARISON_NEVER,
      .MaxLOD = D3D11_FLOAT32_MAX,
  };
  return SUCCEEDED(state.device->CreateBlendState(&blend_desc, &state.blend_clouds))
         && SUCCEEDED(state.device->CreateRasterizerState(&rasterizer_desc, &state.rasterizer))
         && SUCCEEDED(state.device->CreateSamplerState(&sampler_desc, &state.sampler))
         && SUCCEEDED(state.device->CreateVertexShader(__final_vertex_shader.data(), __final_vertex_shader.size(), nullptr,
                                                       &state.vertex_shader))
         && SUCCEEDED(state.device->CreateComputeShader(__water_sky_cameras.data(), __water_sky_cameras.size(), nullptr,
                                                        &state.cameras_shader))
         && SUCCEEDED(state.device->CreateComputeShader(__water_sky_stars.data(), __water_sky_stars.size(), nullptr,
                                                        &state.stars_shader));
}

// Inside a D3D11StateBackup. The depth buffer has the size of the screen, off with it.
inline void SetTargetState(ID3D11DeviceContext* context, ID3D11BlendState* blend) {
  constexpr D3D11_VIEWPORT VIEWPORT = {.Width = static_cast<float>(SIZE), .Height = static_cast<float>(SIZE), .MaxDepth = 1.f};
  context->RSSetState(state.rasterizer.Get());
  context->RSSetViewports(1u, &VIEWPORT);
  context->OMSetDepthStencilState(nullptr, 0u);
  context->OMSetBlendState(blend, nullptr, 0xFFFFFFFFu);
}

// Behind the game's sky draw: its pixel shader, textures and parameters (b2) are still bound.
inline void DrawSky(reshade::api::command_list* cmd_list) {
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  ComPtr<ID3D11Device> device;
  context->GetDevice(&device);
  if (state.device != device.Get()) {
    state = {.device = device.Get()};
    if (!CreateCube(context) || !CreateSkyColors() || !CreateMatrices() || !CreatePipeline()) {
      state = {};  // tried again at the next frame
      return;
    }
  }

  const D3D11StateBackup state_backup(context);
  SetTargetState(context, state.blend_sky.Get());
  context->IASetInputLayout(nullptr);
  context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  context->VSSetShader(state.vertex_shader.Get(), nullptr, 0u);
  context->HSSetShader(nullptr, nullptr, 0u);
  context->DSSetShader(nullptr, nullptr, 0u);
  context->GSSetShader(nullptr, nullptr, 0u);
  for (size_t i = 0u; i < FACES.size(); ++i) {
    const std::array<ID3D11Buffer*, 2> matrices = {state.sky_matrices[i].Get(), state.identity.Get()};
    context->PSSetConstantBuffers(0u, static_cast<UINT>(matrices.size()), matrices.data());
    context->OMSetRenderTargets(1u, state.targets[i].GetAddressOf(), nullptr);
    context->Draw(3u, 0u);
  }
  constexpr D3D11_VIEWPORT COLOR_VIEWPORT = {
      .Width = static_cast<float>(SKY_COLOR_SIZE), .Height = static_cast<float>(SKY_COLOR_SIZE), .MaxDepth = 1.f};
  context->RSSetViewports(1u, &COLOR_VIEWPORT);
  for (size_t i = 0u; i < FACES.size(); ++i) {
    context->PSSetConstantBuffers(0u, 1u, state.sky_matrices[i].GetAddressOf());
    context->OMSetRenderTargets(1u, state.sky_color_targets[i].GetAddressOf(), nullptr);
    context->Draw(3u, 0u);
  }
  state.has_sky = true;
  state.has_cameras = false;
  state.has_star_constants = false;
  clouds_context = context;
}

// Runs a shader on the constants of the game's vertex shader (b0..b3) and hands the blocks it writes to the buffers.
inline void WriteConstants(reshade::api::command_list* cmd_list, ID3D11ComputeShader* shader,
                           std::span<const ComPtr<ID3D11Buffer>> outputs, UINT block_bytes) {
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  const ComputeBackup compute_backup(cmd_list);
  for (UINT slot = 0u; slot < 4u; ++slot) {
    ComPtr<ID3D11Buffer> buffer;
    if (ComPtr<ID3D11DeviceContext1> context1; SUCCEEDED(context->QueryInterface(IID_PPV_ARGS(&context1)))) {
      UINT first_constant = 0u;
      UINT num_constants = 0u;
      context1->VSGetConstantBuffers1(slot, 1u, &buffer, &first_constant, &num_constants);
      context1->CSSetConstantBuffers1(slot, 1u, buffer.GetAddressOf(), &first_constant, &num_constants);
    } else {
      context->VSGetConstantBuffers(slot, 1u, &buffer);
      context->CSSetConstantBuffers(slot, 1u, buffer.GetAddressOf());
    }
  }
  context->CSSetConstantBuffers(4u, 1u, state.faces.GetAddressOf());
  context->CSSetUnorderedAccessViews(0u, 1u, state.constants_uav.GetAddressOf(), nullptr);
  context->CSSetShader(shader, nullptr, 0u);
  context->Dispatch(1u, 1u, 1u);
  for (UINT i = 0u; i < outputs.size(); ++i) {
    const D3D11_BOX box = {.left = i * block_bytes, .right = (i + 1u) * block_bytes, .bottom = 1u, .back = 1u};
    context->CopySubresourceRegion(outputs[i].Get(), 0u, 0u, 0u, 0u, state.constants_output.Get(), 0u, &box);
  }
}

// Before one of the game's star draws (with the same arguments), all three have the same constants. sky_slot: where the
// pixel shader reads the sky.
inline void DrawStars(reshade::api::command_list* cmd_list, UINT sky_slot, uint32_t index_count, uint32_t instance_count,
                      uint32_t first_index, int32_t vertex_offset, uint32_t first_instance) {
  if (!state.has_star_constants) {
    WriteConstants(cmd_list, state.stars_shader.Get(), state.star_constants, STAR_BYTES);
    state.has_star_constants = true;
  }
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  const D3D11StateBackup state_backup(context);

  // The game's blending, but the cube map keeps its alpha.
  ComPtr<ID3D11BlendState> blend;
  context->OMGetBlendState(&blend, nullptr, nullptr);
  D3D11_BLEND_DESC blend_desc = CD3D11_BLEND_DESC(CD3D11_DEFAULT{});
  if (blend != nullptr) {
    blend->GetDesc(&blend_desc);
  }
  blend_desc.RenderTarget[0].RenderTargetWriteMask &= COLOR_ONLY;
  if (FAILED(state.device->CreateBlendState(&blend_desc, blend.ReleaseAndGetAddressOf()))) return;
  SetTargetState(context, blend.Get());

  const auto& parameters = state.star_constants.back();
  context->VSSetConstantBuffers(3u, 1u, parameters.GetAddressOf());
  context->PSSetConstantBuffers(0u, 1u, parameters.GetAddressOf());
  for (size_t i = 0u; i < FACES.size(); ++i) {
    context->VSSetConstantBuffers(2u, 1u, state.star_constants[i].GetAddressOf());
    context->PSSetShaderResources(sky_slot, 1u, state.sky_colors[i].GetAddressOf());
    context->OMSetRenderTargets(1u, state.targets[i].GetAddressOf(), nullptr);
    context->DrawIndexedInstanced(index_count, instance_count, first_index, vertex_offset, first_instance);
  }
}

// Before one of the game's cloud draws (with the same arguments): all but the camera and the target is its own.
inline void DrawClouds(reshade::api::command_list* cmd_list, uint32_t index_count, uint32_t first_index, int32_t vertex_offset) {
  if (!state.has_cameras) {
    WriteConstants(cmd_list, state.cameras_shader.Get(), state.cameras, CAMERA_BYTES);
    state.has_cameras = true;
  }
  auto* context = reinterpret_cast<ID3D11DeviceContext*>(cmd_list->get_native());
  const D3D11StateBackup state_backup(context);
  SetTargetState(context, state.blend_clouds.Get());
  for (size_t i = 0u; i < FACES.size(); ++i) {
    context->VSSetConstantBuffers(0u, 1u, state.cameras[i].GetAddressOf());
    context->OMSetRenderTargets(1u, state.targets[i].GetAddressOf(), nullptr);
    context->DrawIndexed(index_count, first_index, vertex_offset);
  }
}

// The finished sky for the trace, smaller mips for waves that spread the view.
inline ID3D11ShaderResourceView* View(ID3D11DeviceContext* context) {
  if (!state.has_sky) return nullptr;
  if (clouds_context.exchange(nullptr) != nullptr) {
    context->GenerateMips(state.srv.Get());
  }
  return state.srv.Get();
}

}  // namespace water_sky
