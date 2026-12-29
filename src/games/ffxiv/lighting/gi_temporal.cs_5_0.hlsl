// Screen space GI, temporal accumulation (half res). The pixel is reprojected into the previous
// frame with the camera's view to previous view matrix; the history counts if its stored view
// distance matches the reprojected one (no disocclusion). It is clamped to the current frame's
// 3x3 neighborhood (mean +- GI_CLAMP_SIGMA standard deviations), so light that switches on or off
// and moving characters don't trail for ~15 frames; wide enough for gi_main's noise. Alpha keeps
// the view distance.
#include "./gi_common.hlsli"

Texture2D<uint4> geometry : register(t0);  // gi_prepass: view position (float bits), packed normal
Texture2D<float4> current : register(t1);  // gi_main's output
Texture2D<float4> history : register(t2);  // last frame's accumulated result (unbound: none)
RWTexture2D<float4> output : register(u0);

// Few directions per frame in gi_main: about 15 frames averaged where the history holds.
static const float GI_HISTORY_WEIGHT = 0.93f;
// Clamp window: gi_main's few directions per frame make neighbors scatter strongly, a tight window
// would let that noise through.
static const float GI_CLAMP_SIGMA = 2.f;

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
  uint2 size;
  output.GetDimensions(size.x, size.y);
  if (any(id.xy >= size)) return;

  const float4 now = current.Load(int3(id.xy, 0));
  const float3 position = asfloat(geometry.Load(int3(id.xy, 0)).xyz);
  if (!GiIsSurface(position)) {
    output[id.xy] = now;
    return;
  }

  uint2 history_size;
  history.GetDimensions(history_size.x, history_size.y);
  float weight = 0.f;
  float3 accumulated = 0.f;
  if (history_size.x == size.x && history_size.y == size.y) {
    const float3 previous_position = GiViewToPrevView(position);
    const float4 clip = GiTransform(GI_PROJECTION_PREV, previous_position);
    if (clip.w > 0.f) {
      // GiClipToPixel gives pixel centers (x + 0.5); half res texel t sits at full res 2t + 1.5.
      const int2 previous_pixel = int2(floor((GiClipToPixel(clip) - 1.5f) * 0.5f + 0.5f));
      if (all(previous_pixel >= 0) && all(previous_pixel < int2(size))) {
        const float4 previous = history.Load(int3(previous_pixel, 0));
        const float expected = length(previous_position);
        if (abs(previous.a - expected) < 0.05f * expected) {
          weight = GI_HISTORY_WEIGHT;
          float3 sum = 0.f;
          float3 sum_squared = 0.f;
          [unroll]
          for (int y = -1; y <= 1; ++y) {
            [unroll]
            for (int x = -1; x <= 1; ++x) {
              const float3 value = current.Load(int3(clamp(int2(id.xy) + int2(x, y), 0, int2(size) - 1), 0)).rgb;
              sum += value;
              sum_squared += value * value;
            }
          }
          const float3 mean = sum / 9.f;
          const float3 sigma = sqrt(max(sum_squared / 9.f - mean * mean, 0.f));
          accumulated = clamp(previous.rgb, mean - GI_CLAMP_SIGMA * sigma, mean + GI_CLAMP_SIGMA * sigma);
        }
      }
    }
  }
  output[id.xy] = float4(lerp(now.rgb, accumulated, weight), length(position));
}
