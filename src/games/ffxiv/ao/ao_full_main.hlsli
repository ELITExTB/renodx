// Full resolution GT-VBAO main pass. Dispatched by the addon right after the game's AO main pass
// (0xB88AE7DF), so its camera constants (b0), XeGTAO constants (b1) and Hilbert LUT (t1) are still
// bound. t20 is the mod's full res depth pyramid (x linear depth, y material thin compensation,
// 6 mips), t21 the game's full res G-buffer normals.
//
// Auto thickness (CUSTOM_AO_THICKNESS_MODE 0): instead of one fixed thickness behind every sample,
// each occluder's thickness follows its own extent along the slice (a fence post stays thin, a wall
// gets deep), after bjornornorn's GT-VBAO thickness heuristic (shadertoy.com/view/3clGWB) and
// TinyTexel's visibility bitmask Shadertoys (both under the MIT option of their CC0 / MIT dual
// license), as used in Musa's MGSV mod (mqhaji/renodx, MIT); concept by Melchior, own
// implementation. Built twice (ao_full_main = fixed, ao_full_main_auto = AO_AUTO_THICKNESS), so the
// fixed path keeps its registers and costs. Both sides of a slice are walked outwards together (two
// independent fetches per step), each with its own occluder state (AutoSide): a new occluder starts after
// the sky or the screen edge, or at a depth jump that doesn't continue the slope in 1 / z (affine
// in screen space on any plane, so floors and walls stay one occluder); its thickness is the
// occluder's length so far (plus half the gap before its first sample), randomly scaled per slice
// side (antithetic between the two sides, so they average out) and capped. Consecutive samples of
// one occluder are joined (no gaps between the coarse steps), and the back reaches at least the
// occluder start's back. The angles are only computed for samples that pass the falloff.
// Foliage (Auto only): grass and bushes (material category 7, flagged in the pyramid's y) don't
// close their sectors but let part of the light through, half behind one foliage occluder, a
// quarter behind more, as the foliage masks of Musa's MGSV mod (MIT); own implementation on the
// cosine weighted slice integral.
#include "./ao_full_common.hlsli"

cbuffer g_CameraParameter : register(b0) {
  row_major float3x4 m_ViewMatrix : packoffset(c0);
}

// [0] x radius, y far radius multiplier, z falloff range  [1] xy depth unpack, z distribution power,
// w thin occluder compensation  [2] half res size/pixel size  [3] uv -> view ray
// [4] x noise index, y final power, z half res view space pixel size per unit depth  [5] material ids
cbuffer cConstant0 : register(b1) {
  float4 cConstant0[6] : packoffset(c0);
}

Texture2D<float4> g_srcHilbertLUTT : register(t1);
Texture2D<float2> g_PyramidT : register(t20);          // full res linear depth + thin compensation, 6 mips
Texture2D<float4> g_FullNormalT : register(t21);       // full res G-buffer: xyz world normal + 0.5, w material
RWTexture2D<float2> u_ao : register(u0);  // x, y: AO (y: without sky occlusion, the same here)
RWTexture2D<float> u_edges : register(u1);
RWTexture2D<float4> u_bent : register(u2);  // mod: view space bent normal * 0.5 + 0.5, w: linear open cone (optional)

static uint2 g_size;

float FastACos(float x) {
  float res = -0.156583f * abs(x) + AO_PI_HALF;
  res *= sqrt(1.f - abs(x));
  return x >= 0.f ? res : AO_PI - res;
}

static const uint PYRAMID_MIPS = 6u;

float2 LoadPyramid(int2 pixel, uint mip) {
  int2 mip_size = max(int2(g_size >> mip), int2(1, 1));
  return g_PyramidT.Load(int3(clamp(pixel >> mip, int2(0, 0), mip_size - 1), mip));
}

float LinearDepth(int2 pixel) {
  return LoadPyramid(pixel, 0u).x;
}

float3 ViewPosition(float2 uv, float z) {
  return float3((cConstant0[3].xy * uv + cConstant0[3].zw) * z, z);
}

float SliceIntegral(float h, float n, float cos_n, float sin_n) {
  float value = 0.25f * (-cos(2.f * h - n) + cos_n + 2.f * h * sin_n);
  return h >= 0.f ? value : -value;
}

// Antiderivative of cos(theta - n) * (sin(theta), cos(theta)) for the bent normal along a slice:
// x along ortho_dir, y along view_vec.
float2 SliceBentAntiderivative(float h, float n, float cos_n, float sin_n) {
  float s2, c2;
  sincos(2.f * h - n, s2, c2);
  return float2(0.5f * h * sin_n - 0.25f * c2, 0.5f * h * cos_n + 0.25f * s2);
}

// Cosine-weighted visibility (x) and bent normal components along (ortho_dir, view_vec) (yz) over
// the sectors set in mask, evaluated per run of consecutive set bits.
float3 MaskVisibilityAndBent(uint mask, float n, float cos_n, float sin_n, bool want_bent) {
  float vis = 0.f;
  float2 bent = 0.f.xx;
  [loop]
  while (mask != 0u) {
    const uint first = firstbitlow(mask);
    const uint after = ~mask & (0xFFFFFFFFu << first);
    const uint last = after != 0u ? firstbitlow(after) : 32u;
    const float h0 = n - AO_PI_HALF + AO_PI * float(first) / 32.f;
    const float h1 = n - AO_PI_HALF + AO_PI * float(last) / 32.f;
    vis += SliceIntegral(h1, n, cos_n, sin_n) - SliceIntegral(h0, n, cos_n, sin_n);
    if (want_bent) {
      bent += SliceBentAntiderivative(h1, n, cos_n, sin_n) - SliceBentAntiderivative(h0, n, cos_n, sin_n);
    }
    mask = (last >= 32u) ? 0u : (mask & (0xFFFFFFFFu << last));
  }
  return float3(vis, bent);
}

uint SectorMask(float a, float b, float n) {
  float t0 = saturate((a - (n - AO_PI_HALF)) / AO_PI);
  float t1 = saturate((b - (n - AO_PI_HALF)) / AO_PI);
  // An empty interval covers no sector (both ends beyond the same horizon saturate to one value,
  // and the quantization below would still set that edge's sector).
  if (t1 <= t0) return 0u;
  uint start = min((uint)(t0 * 32.f), 31u);
  uint end = (uint)ceil(t1 * 32.f);
  uint count = end > start ? end - start : 0u;
  uint bits = count >= 32u ? 0xFFFFFFFFu : ((1u << count) - 1u);
  return bits << start;
}

#if AO_AUTO_THICKNESS
// Occluder state of one slice side. Kept in a struct per side (not arrays indexed by side, which
// fxc may put in indexable temporaries, i.e. memory), and small: the flags share one uint, 1 / z
// comes from the previous point, the start's view ray is computed when needed.
#define AUTO_ACTIVE     1u
#define AUTO_SEPARATED  2u
#define AUTO_SLOPE_ONE  4u  // slope samples in bits 2..3 (0..2)
struct AutoSide {
  float3 start;           // first sample of the current occluder
  float start_inv_len;     // 1 / its distance (the back is pushed along its view ray)
  float3 previous_point;
  float previous_inv_z;
  float previous_slope;
  float previous_coord;   // screen position along the slice of the last depth (center: 0)
  float previous_offset;  // and off the slice (mip texels are snapped)
  float previous_error;
  float last_front_cos;   // > 1: no previous sample to join
  float skipped_run;
  uint flags;
  uint leaves;  // sectors of the current occluder's foliage samples, counted once it ends
};

struct AutoContext {
  int2 pixel;
  float3 position;
  float3 view_vec;
  float2 slice_dir;
  float2 cross_dir;
  float2 pixel_size;
  float gap_scale;
  float max_thickness;
  float falloff_mul;
  float falloff_add;
  float n;
};

// The foliage occluder on this side ended: its sectors count as one more foliage layer.
void AutoFlushLeaves(inout AutoSide side, inout uint leaf_once, inout uint leaf_more) {
  leaf_more |= leaf_once & side.leaves;
  leaf_once |= side.leaves;
  side.leaves = 0u;
}

AutoSide AutoSideInit(float3 center_point) {
  AutoSide side;
  side.start = center_point;
  side.start_inv_len = rsqrt(max(dot(center_point, center_point), 1e-8f));
  side.previous_point = center_point;
  side.previous_inv_z = 1.f / center_point.z;
  side.previous_slope = 0.f;
  side.previous_coord = 0.f;
  side.previous_offset = 0.f;
  side.previous_error = 0.f;
  side.last_front_cos = 2.f;
  side.skipped_run = 0.f;
  side.flags = AUTO_ACTIVE | AUTO_SLOPE_ONE;
  side.leaves = 0u;
  return side;
}

// One step outwards on one side (dir_sign 1 or -1, a literal at both calls): updates the occluder
// state, returns the sector bits it occludes; foliage tells whether the sample is grass or bushes,
// starts whether it begins a new occluder.
uint AutoStep(inout AutoSide side, AutoContext c, float dir_sign, float thickness_scale, float distance_px, uint mip,
              int2 mip_size, float step_noise, inout float3 debug, out bool foliage, out bool starts) {
  foliage = false;
  starts = false;
  if ((side.flags & AUTO_ACTIVE) == 0u) return 0u;
  const int2 sample_pixel = c.pixel + int2(round(c.slice_dir * (dir_sign * distance_px)));
  if (any(sample_pixel < 0) || any(sample_pixel >= int2(g_size))) {
    side.flags = 0u;
    return 0u;
  }
  const int2 mip_texel = clamp(sample_pixel >> mip, int2(0, 0), mip_size - 1);
  // At the center of the mip texel the depth belongs to (else points of a plane land off it), and
  // where that is along and off the slice.
  const float2 sample_uv = (float2(mip_texel) + 0.5f) * float(1u << mip) * c.pixel_size;
  const float2 screen_offset = sample_uv * float2(g_size) - (float2(c.pixel) + 0.5f);
  const float coord = dir_sign * dot(screen_offset, c.slice_dir);
  if (coord <= side.previous_coord + 0.25f) return 0u;  // the same depth as the step before
  const float gap = coord - side.previous_coord;
  const float inv_gap = 1.f / gap;
  const float cross_offset = dot(screen_offset, c.cross_dir);
  // How far the snapping moved this step off the slice, relative to its length: the slope test
  // allows that much more (else floors seen at a grazing angle break up).
  const float snap_error = min(abs(cross_offset - side.previous_offset) * inv_gap, 0.25f);
  side.previous_coord = coord;
  side.previous_offset = cross_offset;
  const float2 tap = g_PyramidT.Load(int3(mip_texel, mip));
  const float sample_z = tap.x;
  foliage = tap.y > 0.5f;
  if (sample_z <= 0.f || sample_z >= 65000.f) {  // sky: the next sample starts a new occluder
    side.flags = AUTO_ACTIVE | AUTO_SEPARATED;  // slope samples 0
    side.previous_error = 0.f;
    side.last_front_cos = 2.f;
    return 0u;
  }
  const float3 sample_point = ViewPosition(sample_uv, sample_z);
  const float3 delta = sample_point - c.position;

  // A new occluder: after the sky, or a step mostly along the view ray that doesn't continue the
  // slope (in 1 / z, affine in screen space on a plane) of the two before.
  const float3 step_offset = sample_point - side.previous_point;
  const float along_view = dot(step_offset, c.view_vec);
  const float3 across = step_offset - along_view * c.view_vec;
  const float sample_inv_z = 1.f / sample_z;
  const float change = sample_inv_z - side.previous_inv_z;
  const float slope_change = change * inv_gap;  // per pixel
  const uint slope_samples = (side.flags >> 2u) & 3u;
  const bool along_surface = slope_samples >= 2u
                             && abs(slope_change - side.previous_slope)
                                    <= (0.25f + snap_error + side.previous_error)
                                           * max(abs(slope_change), abs(side.previous_slope));
  side.previous_slope = slope_change;
  side.previous_error = snap_error;
  // Steeper than about 26 degrees to the view ray (scaled with the thickness scale).
  const bool depth_jump = along_view * along_view > 4.263158f * thickness_scale * thickness_scale * dot(across, across);
  starts = (side.flags & AUTO_SEPARATED) != 0u || (!along_surface && depth_jump);
  side.flags = AUTO_ACTIVE | (min(slope_samples + 1u, 2u) << 2u);
  if (starts) {
    side.start = sample_point;
    side.start_inv_len = rsqrt(max(dot(sample_point, sample_point), 1e-8f));
    side.skipped_run = 0.5f * sample_z * c.gap_scale * gap;
  }
  side.previous_point = sample_point;
  side.previous_inv_z = sample_inv_z;
  const float delta_sq = dot(delta, delta);
  if (delta_sq < 1e-10f) {
    side.last_front_cos = 2.f;
    return 0u;
  }
  const float inv_delta_len = rsqrt(delta_sq);
  const float front_cos = clamp(dot(delta, c.view_vec) * inv_delta_len, -1.f, 1.f);
  // Joined to the previous sample of the same occluder: from its front on.
  const float join_cos = (!starts && side.last_front_cos <= 1.f) ? side.last_front_cos : 2.f;
  side.last_front_cos = front_cos;

  [branch]
  if (CUSTOM_AO_DEBUG >= 2.5f && CUSTOM_AO_DEBUG < 4.5f) {  // debug views 3 / 4: every sample, also the ones the falloff drops
    const float debug_thickness = min(thickness_scale * (side.skipped_run + length(sample_point - side.start)), c.max_thickness);
    debug += float3(1.f, debug_thickness / c.max_thickness, starts ? 1.f : 0.f);
  }

  // Distance falloff, isotropic (the fixed path's thin compensation is what this replaces).
  const float weight = saturate(delta_sq * inv_delta_len * c.falloff_mul + c.falloff_add);
  if (weight <= step_noise) return 0u;

  // The back: pushed along the sample's own view ray, at least as far as the occluder start's back.
  const float thickness = min(thickness_scale * (side.skipped_run + length(sample_point - side.start)), c.max_thickness);
  const float own_inv_len = starts ? side.start_inv_len : rsqrt(max(dot(sample_point, sample_point), 1e-8f));
  const float3 own_back = sample_point * (1.f + thickness * own_inv_len) - c.position;
  const float3 start_back = side.start * (1.f + thickness * side.start_inv_len) - c.position;
  const float2 back_sq = max(float2(dot(own_back, own_back), dot(start_back, start_back)), 1e-10f);
  const float2 back_cos = float2(dot(own_back, c.view_vec), dot(start_back, c.view_vec)) * rsqrt(back_sq);
  const bool joined = join_cos <= 1.f;
  const float front = FastACos(joined ? max(front_cos, join_cos) : front_cos);
  const float back = FastACos(clamp(min(min(back_cos.x, back_cos.y), joined ? join_cos : 1.f), -1.f, 1.f));
  const float a = dir_sign > 0.f ? front : -back;
  const float b = dir_sign > 0.f ? back : -front;
  return SectorMask(min(a, b), max(a, b), c.n);
}
#endif

[numthreads(8, 8, 1)]
void main(uint3 vThreadID : SV_DispatchThreadID) {
  g_FullNormalT.GetDimensions(g_size.x, g_size.y);
  const int2 pixel = int2(vThreadID.xy);
  if (any(vThreadID.xy >= g_size)) return;
  const float2 pixel_size = 1.f / float2(g_size);

  // Debug view 5 (Material IDs): the G-buffer's material category (index >> 5, 0..7) as 0..1, to
  // find out whether foliage has a category of its own (the game's extra thin compensation is on
  // 1 and 7).
  if (CUSTOM_AO_DEBUG >= 4.5f && CUSTOM_AO_DEBUG < 5.5f) {
    const uint material = ((uint)(g_FullNormalT.Load(int3(pixel, 0)).w * 255.f + 0.5f)) >> 5;
    u_ao[pixel] = (float(material) / 7.f).xx;
    return;
  }

  bool write_bent = false;
  if (CUSTOM_AO_BENT_NORMALS > 0.f || CUSTOM_AO_SPECULAR_OCCLUSION > 0.f || CUSTOM_AO_DEBUG >= 5.5f) {
    uint2 bent_size;
    u_bent.GetDimensions(bent_size.x, bent_size.y);
    write_bent = bent_size.x != 0u;
  }

  // Depth edges (XeGTAO) for the spatial denoiser.
  float center_z = LinearDepth(pixel);
  {
    float4 edges = float4(LinearDepth(pixel + int2(-1, 0)), LinearDepth(pixel + int2(1, 0)),
                          LinearDepth(pixel + int2(0, -1)), LinearDepth(pixel + int2(0, 1)))
                   - center_z;
    float2 slopes = 0.5f * float2(edges.y - edges.x, edges.w - edges.z);
    float4 adjusted = edges + float4(slopes.x, -slopes.x, slopes.y, -slopes.y);
    edges = min(abs(edges), abs(adjusted));
    u_edges[pixel] = center_z > 0.f ? PackEdges(saturate(1.25f - edges / (center_z * 0.011f))) : 1.f;
  }

  if (center_z <= 0.f) {
    u_ao[pixel] = 1.f.xx;
    if (write_bent) u_bent[pixel] = float4(0.5f, 0.5f, 1.f, 1.f);
    return;
  }

  uint frame = ((uint)cConstant0[4].x) & 63u;
  uint hilbert = (uint)(g_srcHilbertLUTT.Load(int3(uint2(pixel) & 63u, 0)).x * 65536.f);
  float2 noise = frac(float(hilbert + 288u * frame) * float2(0.754877687f, 0.569840312f) + 0.5f);

  float3 normal_raw = g_FullNormalT.Load(int3(pixel, 0)).xyz - 0.5f;
  float3 normal = normalize(float3(
      dot(m_ViewMatrix._m00_m01_m02, normal_raw),
      dot(m_ViewMatrix._m10_m11_m12, normal_raw),
      -dot(m_ViewMatrix._m20_m21_m22, normal_raw)));

  float2 uv = (float2(pixel) + 0.5f) * pixel_size;
  float pixel_z = center_z * 0.9992f;
  float3 position = ViewPosition(uv, pixel_z);
  float3 view_vec = normalize(-position);
  // Back facing normals bent towards the view; the bias keeps one exactly opposite from becoming zero.
  const float normal_dot_view = dot(normal, view_vec);
  if (normal_dot_view < 0.f) normal = normalize(normal + (1e-3f - normal_dot_view) * view_vec);

  float effect_radius = AoEffectRadius(cConstant0[0], pixel_z);
  float falloff_range = cConstant0[0].z * effect_radius;
  float falloff_mul = -1.f / falloff_range;
  float falloff_add = (1.f - cConstant0[0].z) * effect_radius / falloff_range + 1.f;
  float thickness = effect_radius * CUSTOM_AO_THICKNESS;
  bool use_material = LoadPyramid(pixel, 0u).y == 0.f;

  // Constants are for half resolution: a full resolution pixel is half as large.
  float screen_radius = effect_radius / (cConstant0[4].z * 0.5f * pixel_z);
  float visibility = saturate((20.f - screen_radius) * 0.005f) * 0.5f;
  float min_s = 1.3f / screen_radius;

  const uint quality = (uint)CUSTOM_AO_QUALITY;
  const uint slice_count = quality == 0u ? 4u : (quality == 1u ? 6u : (quality == 2u ? 8u : 9u));
  const uint step_count = quality == 0u ? 4u : (quality == 1u ? 6u : (quality == 2u ? 8u : 12u));
  const float thin_base = 1.f + cConstant0[1].w;
#if AO_AUTO_THICKNESS
  // Auto thickness: cap, the unbiased center for the first slope, a third noise dimension for the
  // thickness scale, and the debug view sums.
  const float max_thickness = min(effect_radius * 2.f, 4.f);
  const float3 center_point = ViewPosition(uv, center_z);  // unbiased: the first slope
  const float thickness_noise = frac(float(hilbert + 288u * frame) * 0.430159709f + 0.37f);
  float3 debug_sums = 0.f;  // samples, thickness / cap, occluder starts
  // Thickness Mode 0 (Auto): grass and bushes partly transparent; 2 (Auto, Solid Foliage): not.
  const bool foliage_enabled = CUSTOM_AO_THICKNESS_MODE == 0.f;
#endif

  float3 bent_sum = 0.f.xxx;
  float3 full_bent_sum = 0.f.xxx;
  float bent_open_vis_sum = 0.f;
  float bent_full_vis_sum = 0.f;
  bool any_occluded = false;

  [loop]
  for (uint slice = 0u; slice < slice_count; ++slice) {
    float phi = (float(slice) + noise.x) * (AO_PI / float(slice_count));
    float sin_phi, cos_phi;
    sincos(phi, sin_phi, cos_phi);
    float2 omega = float2(cos_phi, -sin_phi) * screen_radius;

    float3 direction = float3(cos_phi, sin_phi, 0.f);
    float3 ortho_direction = direction - dot(direction, view_vec) * view_vec;
    float3 ortho_dir = normalize(ortho_direction);
    float3 axis = normalize(cross(ortho_direction, view_vec));
    float3 projected_normal = normal - axis * dot(normal, axis);
    float sign_n = sign(dot(ortho_direction, projected_normal));
    float projected_length = length(projected_normal);
    float cos_n = saturate(dot(projected_normal, view_vec) / max(projected_length, 1e-6f));
    float n = sign_n * FastACos(cos_n);
    float sin_n_s = sin(n);
    float cos_n_s = cos(n);

    uint occluded = 0u;
#if AO_AUTO_THICKNESS
    uint leaf_once = 0u;  // sectors behind at least one foliage occluder
    uint leaf_more = 0u;  // behind two or more
#endif

#if AO_AUTO_THICKNESS
    {
      AutoContext c;
      c.pixel = pixel;
      c.position = position;
      c.view_vec = view_vec;
      c.slice_dir = float2(cos_phi, -sin_phi);
      c.cross_dir = float2(sin_phi, cos_phi);
      c.pixel_size = pixel_size;
      // Meters per pixel along the slice per meter of depth.
      c.gap_scale = length(cConstant0[3].xy * pixel_size * c.slice_dir);
      c.max_thickness = max_thickness;
      c.falloff_mul = falloff_mul;
      c.falloff_add = falloff_add;
      c.n = n;
      const float slice_u = frac(thickness_noise + float(slice) * 0.618034f);
      const float phase = frac(noise.y + float(slice) * 0.618034f);
      // Both sides stepped together (two independent fetches per step), thickness scale
      // antithetic between them: 0.62 .. 1.62.
      const float scale_positive = exp2(1.4f * slice_u - 0.7f);
      const float scale_negative = 1.f / scale_positive;
      AutoSide positive = AutoSideInit(center_point);
      AutoSide negative = AutoSideInit(center_point);
      [loop]
      for (uint step = 0u; step < step_count && ((positive.flags | negative.flags) & AUTO_ACTIVE) != 0u && occluded != 0xFFFFFFFFu; ++step) {
        // The same distribution as the fixed path, at least one pixel further per step (the slope
        // needs a gap).
        const float s = pow((float(step) + phase) / float(step_count), cConstant0[1].z) + min_s;
        const float distance_px = max(s * screen_radius, float(step) + 1.f);
        if (distance_px > screen_radius + 2.f) break;
        const uint mip = (uint)clamp(log2(distance_px) - 3.3f + 0.5f, 0.f, float(PYRAMID_MIPS - 1u));
        const int2 mip_size = max(int2(g_size >> mip), int2(1, 1));
        const float step_noise = frac(phase + float(step) * 0.618034f);
        bool foliage_positive, foliage_negative, starts_positive, starts_negative;
        const uint bits_positive = AutoStep(positive, c, 1.f, scale_positive, distance_px, mip, mip_size, step_noise,
                                            debug_sums, foliage_positive, starts_positive);
        const uint bits_negative = AutoStep(negative, c, -1.f, scale_negative, distance_px, mip, mip_size, step_noise,
                                            debug_sums, foliage_negative, starts_negative);
        // Grass and bushes let part of the light through (Mode Auto, not "Auto, Solid Foliage"):
        // sectors behind one foliage occluder keep half, behind more a quarter. Counted per
        // occluder (its samples overlap), when it ends; solid samples close their sectors per side.
        if (starts_positive) AutoFlushLeaves(positive, leaf_once, leaf_more);
        if (starts_negative) AutoFlushLeaves(negative, leaf_once, leaf_more);
        if (foliage_enabled && foliage_positive) positive.leaves |= bits_positive;
        else occluded |= bits_positive;
        if (foliage_enabled && foliage_negative) negative.leaves |= bits_negative;
        else occluded |= bits_negative;
      }
      AutoFlushLeaves(positive, leaf_once, leaf_more);
      AutoFlushLeaves(negative, leaf_once, leaf_more);
    }
#else
    [loop]
    for (uint step = 0u; step < step_count; ++step) {
      float step_noise = frac(noise.y + float(slice + step * slice_count) * 0.618034f);
      float s = (float(step) + step_noise) / float(step_count);
      s = pow(s, cConstant0[1].z) + min_s;
      float2 offset_px = round(s * omega);
      // Full res depth near the pixel, the game's half res mips further out (mip n+1 = half mip n).
      // Depth pyramid: mip by sample distance (XeGTAO), nearest mip, one fetch per sample.
      uint mip = (uint)clamp(log2(length(offset_px)) - 3.3f + 0.5f, 0.f, float(PYRAMID_MIPS - 1u));

      [unroll]
      for (int side = 0; side < 2; ++side) {
        float side_sign = side == 0 ? 1.f : -1.f;
        int2 sample_pixel = pixel + int2(side_sign * offset_px);
        float2 sample_uv = (float2(sample_pixel) + 0.5f) * pixel_size;
        float2 tap = LoadPyramid(sample_pixel, mip);
        float sample_z = tap.x;
        float3 delta = ViewPosition(sample_uv, sample_z) - position;

        float thin = thin_base;
        if (use_material) thin += tap.y;
        float weight = saturate(length(float3(delta.xy, delta.z * thin)) * falloff_mul + falloff_add);
        if (weight <= step_noise) continue;

        float front = FastACos(clamp(dot(normalize(delta), view_vec), -1.f, 1.f));
        float back = FastACos(clamp(dot(normalize(delta - view_vec * thickness), view_vec), -1.f, 1.f));
        float a = side == 0 ? front : -back;
        float b = side == 0 ? back : -front;
        occluded |= SectorMask(min(a, b), max(a, b), n);
      }
    }
#endif

    // Open sectors summed per run of consecutive open bits: the per sector differences of the
    // integral telescope, so each run needs only its two ends (was 33 evaluations per slice;
    // none when fully occluded, 2 when fully open).
#if AO_AUTO_THICKNESS
    // Not solid: full; behind one foliage occluder: a half; behind more: a quarter.
    float3 open_vb = MaskVisibilityAndBent(~occluded, n, cos_n_s, sin_n_s, write_bent);
    if (foliage_enabled && leaf_once != 0u) {
      open_vb -= 0.5f * MaskVisibilityAndBent(leaf_once & ~occluded, n, cos_n_s, sin_n_s, write_bent);
      if (leaf_more != 0u) {
        open_vb -= 0.25f * MaskVisibilityAndBent(leaf_more & ~occluded, n, cos_n_s, sin_n_s, write_bent);
      }
    }
#else
    float3 open_vb = MaskVisibilityAndBent(~occluded, n, cos_n_s, sin_n_s, write_bent);
#endif

    const float slice_weight = lerp(projected_length, 1.f, 0.05f);
    visibility += slice_weight * open_vb.x;
    if (write_bent) {
      // Factor 2 on ortho_dir approximates the azimuthal average; also accumulate the unoccluded
      // slice sum and pure slice visibility ratio (excluding the far-distance AO floor) so
      // screen-edge perspective distortion and FastACos bias cancel out cleanly.
      bent_sum += projected_length * (2.f * open_vb.y * ortho_dir + open_vb.z * view_vec);
      full_bent_sum += projected_length * (AO_PI * sin_n_s * ortho_dir + AO_PI_HALF * cos_n_s * view_vec);
      bent_open_vis_sum += projected_length * open_vb.x;
      bent_full_vis_sum += projected_length * (cos_n_s + n * sin_n_s);
#if AO_AUTO_THICKNESS
      if (occluded != 0u || (foliage_enabled && leaf_once != 0u)) any_occluded = true;
#else
      if (occluded != 0u) any_occluded = true;
#endif
    }
  }

  visibility /= float(slice_count);
  visibility = pow(max(visibility, 1e-6f), cConstant0[4].y * CUSTOM_AO_STRENGTH);
  // Debug views 3 / 4 (Auto): mean thickness relative to the cap (thin dark, walls bright), share of
  // samples starting an occluder (flat floors and walls dark, edges bright).
#if AO_AUTO_THICKNESS
  if (CUSTOM_AO_DEBUG >= 2.5f && CUSTOM_AO_DEBUG < 4.5f) {
    const float value = CUSTOM_AO_DEBUG < 3.5f ? debug_sums.y : debug_sums.z;
    u_ao[pixel] = (value / max(debug_sums.x, 1.f)).xx;
    return;
  }
#endif
  u_ao[pixel] = saturate(max(0.03f, visibility)).xx;
  if (write_bent) {
    float3 bent_dir = normal;
    const float bent_open_ratio = (bent_full_vis_sum > 1e-6f ? saturate(bent_open_vis_sum / bent_full_vis_sum) : 0.f);
    if (any_occluded && dot(bent_sum, bent_sum) > 1e-6f) {
      // Cancel screen-edge azimuthal projection skew proportionally to pure slice openness so
      // fully/uniformly open surfaces recover exact normal at every FOV while fully occluded
      // pixels keep the geometric normal fallback.
      const float3 expected_full = normal * (float(slice_count) * AO_PI_HALF);
      const float3 corrected = bent_sum - (full_bent_sum - expected_full) * bent_open_ratio;
      const float bent_len_sq = dot(corrected, corrected);
      if (bent_len_sq > 1e-6f) bent_dir = corrected * rsqrt(bent_len_sq);
    }
    // Convert from GT-VBAO view space (+z forward) to Composite/CORTAO view space (-z forward).
    bent_dir.z = -bent_dir.z;
    u_bent[pixel] = float4(bent_dir * 0.5f + 0.5f, bent_open_ratio);
  }
}
