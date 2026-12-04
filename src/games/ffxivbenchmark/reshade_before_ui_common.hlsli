#ifndef SRC_GAMES_FFXIVBENCHMARK_RESHADE_BEFORE_UI_COMMON_HLSLI_
#define SRC_GAMES_FFXIVBENCHMARK_RESHADE_BEFORE_UI_COMMON_HLSLI_
// ReShade Before UI: until the final pass the back buffer holds the game's image 2.2 encoded,
// 1 = UI white (RENODX_INTERMEDIATE_ENCODING). ReShade effects expect the swap chain's encoding:
// scRGB (linear BT.709, 1 = 80 nits), or PQ BT.2020 with HDR10 output. The decode pass reads a copy
// of the game's image (t0) into the swap chain's back buffer, the effects run on that, the encode
// pass reads a copy of the back buffer (t0) and writes the game's image.
#include "./common.hlsli"

Texture2D<float4> g_SourceT : register(t0);

float3 IntermediateToSwapChain(float3 color) {
  float3 nits = renodx::color::gamma::DecodeSafe(color, 2.2f) * RENODX_GRAPHICS_WHITE_NITS;
  // Same peak limit as the final pass (SwapChainPass scales the brightest channel down to the
  // peak), so the effects see what the display gets.
  nits *= RENODX_PEAK_WHITE_NITS / max(max(max(nits.r, nits.g), nits.b), RENODX_PEAK_WHITE_NITS);
  [branch]
  if (RENODX_SWAP_CHAIN_OUTPUT_PRESET == renodx::draw::SWAP_CHAIN_OUTPUT_PRESET_HDR10) {
    return renodx::draw::EncodeColor(renodx::color::bt2020::from::BT709(nits), renodx::draw::ENCODING_PQ);
  }
  return renodx::draw::EncodeColor(nits, renodx::draw::ENCODING_SCRGB);
}

float3 SwapChainToIntermediate(float3 color) {
  float3 nits;
  [branch]
  if (RENODX_SWAP_CHAIN_OUTPUT_PRESET == renodx::draw::SWAP_CHAIN_OUTPUT_PRESET_HDR10) {
    nits = renodx::color::bt709::from::BT2020(renodx::draw::DecodeColor(color, renodx::draw::ENCODING_PQ));
  } else {
    nits = renodx::draw::DecodeColor(color, renodx::draw::ENCODING_SCRGB);
  }
  return renodx::color::gamma::EncodeSafe(nits / RENODX_GRAPHICS_WHITE_NITS, 2.2f);
}

#endif  // SRC_GAMES_FFXIVBENCHMARK_RESHADE_BEFORE_UI_COMMON_HLSLI_
