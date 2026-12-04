#ifndef SRC_GAMES_FFXIVBENCHMARK_RCAS_HLSLI_
#define SRC_GAMES_FFXIVBENCHMARK_RCAS_HLSLI_
// Sharpening of the game's image after the upscaler: FidelityFX Robust Contrast Adaptive Sharpening
// (RCAS), ported from AMD's ffx_fsr1.h (FsrRcasF, 32-bit path, without the optional denoise; the film
// grain comes after it, as AMD recommends).
//
// Copyright (c) 2021 Advanced Micro Devices, Inc. All rights reserved.
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
// THE SOFTWARE.
#include "./shared.h"

// RCAS limits the sharpening to what stays inside 0..1. The image here is 2.2 encoded relative to
// UI white and goes above 1 in HDR, so the limits are computed relative to the peak brightness in
// that encoding; the lobe is applied to the unchanged values.
static const float RCAS_LIMIT = 0.25f - (1.f / 16.f);

float3 SharpenIntermediate(Texture2D<float4> source, int2 p) {
  const float3 e = source.Load(int3(p, 0)).rgb;
  if (CUSTOM_SHARPENING <= 0.f) return e;
  uint2 size;
  source.GetDimensions(size.x, size.y);
  const int2 last = int2(size) - 1;
  //    b
  //  d e f
  //    h
  const float3 b = source.Load(int3(clamp(p + int2(0, -1), 0, last), 0)).rgb;
  const float3 d = source.Load(int3(clamp(p + int2(-1, 0), 0, last), 0)).rgb;
  const float3 f = source.Load(int3(clamp(p + int2(1, 0), 0, last), 0)).rgb;
  const float3 h = source.Load(int3(clamp(p + int2(0, 1), 0, last), 0)).rgb;

  const float scale = 1.f / max(pow(RENODX_PEAK_WHITE_NITS / RENODX_GRAPHICS_WHITE_NITS, 1.f / 2.2f), 1.f);
  const float3 sb = saturate(b * scale), sd = saturate(d * scale), se = saturate(e * scale);
  const float3 sf = saturate(f * scale), sh = saturate(h * scale);
  const float3 mn4 = min(min(sb, sd), min(sf, sh));
  const float3 mx4 = max(max(sb, sd), max(sf, sh));
  // Limiters: the lobe weight where the result would clip at 0 or 1.
  const float3 hit_min = min(mn4, se) / max(4.f * mx4, 1e-6f);
  const float3 hit_max = (1.f - max(mx4, se)) / min(4.f * mn4 - 4.f, -1e-6f);
  const float3 lobe3 = max(-hit_min, hit_max);
  const float lobe = max(-RCAS_LIMIT, min(max(max(lobe3.r, lobe3.g), lobe3.b), 0.f)) * CUSTOM_SHARPENING;
  return (lobe * (b + d + f + h) + e) / (4.f * lobe + 1.f);
}

#endif  // SRC_GAMES_FFXIVBENCHMARK_RCAS_HLSLI_
