// scRGB output: runs on present over the whole back buffer, so overlays drawn into it
// before (Dalamud plugin windows) get the same 2.2 decode and UI brightness as the game UI.
#include "../shared.h"

SamplerState sourceSampler_s : register(s0);
Texture2D<float4> sourceTexture : register(t0);

void main(
    float4 vpos : SV_Position,
    float2 texcoord : TEXCOORD,
    out float4 output : SV_Target0) {
  float4 color = sourceTexture.Sample(sourceSampler_s, texcoord.xy);
  output.rgb = renodx::draw::SwapChainPass(color.rgb, vpos.xy);
  if (CUSTOM_SDR_DISPLAY != 0.f) {
    // Windows HDR off: the compositor encodes scRGB with the sRGB curve, the game is graded for a
    // 2.2 display. Pre-correct so the encoded SDR signal matches vanilla (also in the shadows).
    output.rgb = renodx::color::correct::GammaSafe(output.rgb, true, 2.2f);
  }
  output.a = saturate(color.a);
}
