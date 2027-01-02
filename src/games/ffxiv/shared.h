#ifndef SRC_GAMES_FFXIV_SHARED_H_
#define SRC_GAMES_FFXIV_SHARED_H_

// Pushed as 32-bit constants into a constant buffer: keep the size a multiple of 16 bytes
// (4 floats), pad the end when adding fields.
#define PRISM_CUSTOM_MATRIX_FIELDS(name) \
  float name##_0;                        \
  float name##_1;                        \
  float name##_2;                        \
  float name##_3;                        \
  float name##_4;                        \
  float name##_5;                        \
  float name##_6;                        \
  float name##_7;                        \
  float name##_8;

// Bloom Convolution (bloom.hpp, bloom_fft.hlsli): the FFT grid (powers of two) and the window the
// bright pass is resampled into. The zero border is the kernel's reach before light wraps around
// into the picture: up to the whole border, 256 texels across and 128 up or down.
#define BLOOM_FFT_WIDTH         1024u
#define BLOOM_FFT_HEIGHT        512u
#define BLOOM_FFT_ACTIVE_WIDTH  768u
#define BLOOM_FFT_ACTIVE_HEIGHT 384u
#define BLOOM_FFT_PAD_X         128u  // (width - active width) / 2
#define BLOOM_FFT_PAD_Y         64u

struct ShaderInjectData {
  float peak_white_nits;
  float diffuse_white_nits;
  float graphics_white_nits;
  float tone_map_type;

  float tone_map_exposure;
  float tone_map_highlights;
  float tone_map_shadows;
  float tone_map_contrast;

  float tone_map_saturation;
  float custom_lut_strength;
  float custom_black_floor_offset;
  float custom_film_grain;

  float custom_random;
  float custom_bloom_radius;
  float custom_vignette;
  float swap_chain_custom_color_space;

  float custom_bloom;
  float custom_bloom_saturation;
  float custom_bloom_threshold;
  float custom_bloom_knee;
  float swap_chain_output_preset;

  float custom_ao_mode;
  float custom_ao_quality;
  float custom_ao_strength;
  float custom_ao_radius;
  float custom_ao_thickness;
  float custom_ao_debug;
  float custom_ao_resolution;  // 0 = half (in the game's passes), 1 = full (mod's own passes)
  float custom_ao_backface_boost;
  float custom_ao_slope_compensation;
  float custom_ao_thickness_mode;  // 0 = auto (per occluder), 1 = fixed (AOThickness)
  float custom_brdf_diffuse;          // 0 = Lambert (vanilla), 1 = EON, 2 = Proxima (Callisto), 3 = Hammon
  float custom_brdf_smooth_terminator;
  float custom_sss;
  float custom_sss_length;
  float custom_sss_thickness;
  float custom_sss_strength;
  float custom_sss_point_lights;
  float custom_sdr_display;  // set by the addon: Windows HDR is off
  float custom_frame_index;  // set by the addon: 0..63, temporal noise offset
  float custom_frame_time_ms;  // set by the addon: smoothed frame time
  float custom_motion_blur;
  float custom_motion_blur_shutter;  // shutter speed, 1/x seconds
  float custom_motion_blur_samples;
  float custom_bloom_mode;  // 0 = the game's blur chain, 1 = the mod's pyramid, 2 = Glare, 3 = Convolution (bloom.hpp)
  float custom_hue_shift;   // 0 = hue of the tone mapped signal, 1 = hue of a soft per channel curve (vanilla like)
  float custom_sky_occlusion;        // 0..1, large scale AO from the height map (sky_occlusion.hpp)
  float custom_sky_occlusion_range;  // meters
  float custom_sky_occlusion_quality;  // 0 = 4 directions per frame, 1 = 8
  float custom_sharpening;  // 0..1, RCAS after the upscaler (rcas.hlsli)
  float custom_pupil_scale;  // reactive pupils: iris remap exponent scale, 1 = vanilla (pupils.hpp)
  // RenoDRT (tone mapper 3, renodx::draw::ToneMapPass)
  float tone_map_highlight_saturation;
  float tone_map_blowout;
  float tone_map_flare;
  float tone_map_hue_correction;
  float tone_map_hue_processor;
  float tone_map_working_color_space;
  float tone_map_clamp_color_space;
  float tone_map_clamp_peak;
  float reno_drt_tone_map_method;
  float reno_drt_white_clip;
  float reno_drt_scaling_method;
  // Screen space global illumination (gi.hpp)
  float custom_gi;            // 0 = off, 1 = on
  float custom_gi_debug;      // 1 = only the bounce light in the light buffer
  float custom_gi_strength;   // 1 = physically scaled one bounce
  float custom_gi_radius;     // meters
  float custom_gi_quality;    // 0 Low, 1 Medium, 2 High
  float custom_fog_strength;  // fog opacity scale, 1 = vanilla (Fog_*.hlsl)
  float custom_fog_hue;       // 0..1, fog keeps the hue of the surface behind it, 0 = vanilla
  float custom_motion_blur_camera;  // 0..1, share of the camera's motion in the blur (motion_blur.hpp)
  float custom_motion_blur_object;  // 0..1, share of the objects' own motion in the blur
  // Screen space reflections (ssr.hpp)
  float custom_ssr;                 // 0 = off, 1 = on
  float custom_ssr_strength;        // 0..1, share of the cubemap reflection replaced where a ray hits
  float custom_ssr_quality;         // 0 Low, 1 Medium, 2 High (ray steps)
  float custom_ssr_max_roughness;   // 0..1, rougher surfaces keep the cubemap
  float custom_ssr_debug;           // 1 = only the screen space reflection
  float custom_ssr_fast_rough;      // 1 = shortcuts for rough rays (ssr_trace.cs_5_0.hlsl)
  float custom_water_reflection_sharpness;  // 0 = vanilla mix of trace and blur, 1 = sharp (WaterReflectionMix)
  float custom_scene_capture;  // 1 for one tone map draw: write the scene signal (scene_capture.hpp)
  float custom_prism_primaries;  // 0 = BT.2020 (neutral), 1 = High Integration, 2 = Prism Default, 3 = Custom 1, 4 = Custom 2
  float custom_bloom_glare;      // Glare / Convolution bloom: strength of the stars
  // Per dispatch parameters of the mod's compute passes: set right before a dispatch (which pushes
  // the whole shader data), back to 0 after (bloom.hpp).
  float custom_pass_0;
  float custom_pass_1;
  float custom_pass_2;
  float custom_pass_3;
  float custom_bloom_glare_length;  // Glare / Convolution bloom: length of the star rays (1 = default)
  // Prism Primaries Custom 1 / 2 (pasted in the menu, prism_custom.hpp: the active slot): three
  // 3x3 inset matrices (low, mid, high attenuation) row by row, contiguous (copied as 27 floats
  // at once), then 1 once a valid paste was read.
  PRISM_CUSTOM_MATRIX_FIELDS(custom_prism_inset_low)
  PRISM_CUSTOM_MATRIX_FIELDS(custom_prism_inset_mid)
  PRISM_CUSTOM_MATRIX_FIELDS(custom_prism_inset_high)
  float custom_prism_custom_valid;
  float custom_hue_shift_white;       // Hue Shift: the clip reference is at most this far over the clip (lower = keeps more color)
  float custom_hue_shift_brightness;  // Hue Shift: brightness for the color lost (Helmholtz-Kohlrausch), 0 = lightness kept
  float custom_eye_adaptation_previous;  // the setting at the previous adaptation draw (its damping is undone)
  float custom_eye_adaptation;  // 1 = vanilla, 0 = exposure held at the area's minimum (eye adaptation pass)
  // Prism's own controls in Jon's units (its grading values also use the shared tone map fields
  // above while Prism is selected; user_settings.hpp ApplyDerivedSettings).
  float custom_prism_highlight_definition;  // 1 = neutral
  float custom_prism_shadow_softness;       // 1 = neutral
  float custom_prism_contrast_function;     // 0 = anchored, 1 = POW
  float custom_prism_shoulder;              // 0 = C-infinity rolloff, 1 = C-infinity Reinhard
  float custom_prism_compression;           // rolloff shoulder's compression strength (>= 1)
  float custom_prism_input_gamut;           // 0 off, 1 CIE locus, 2 BT.709, 3 Display P3, 4 BT.2020
  float custom_prism_output_gamut;          // 0 off, 1 BT.709, 2 Display P3, 3 BT.2020 (resolved from Auto)
  float custom_prism_gamut_guard;           // 1 = gamut expansion guard on
  float custom_prism_anchor_in;             // 0.18 = neutral
  float custom_prism_anchor_out;
  float custom_ao_multi_bounce;  // 0..1, Jimenez et al. 2016 multi-bounce diffuse AO in the background composite
  float custom_point_light_specular;  // 0..1, specular intensity of deferred point/spot/area lights (1 = vanilla)
  float custom_point_light_specular_scope;  // 0 = floors, 1 = smooth world (SSR roughness), 2 = world (non-metallic)
  float custom_ao_bent_normals;  // 0..1, bent normal blend for world ambient SH (CORTAO / GT-VBAO Full)
  float custom_ao_specular_occlusion;  // 0..1, bent-normal + roughness specular occlusion on world IBL
  // Parallax occlusion mapping of the background materials (parallax.hpp, parallax.hlsli)
  float custom_parallax;         // 0 = the game's march, 1 = improved
  float custom_parallax_depth;   // depth of the relief, 1 = vanilla (improved only)
  float custom_parallax_shadow;  // 0..1, sun shadows inside the relief; set by the addon, 0 while they can't work
  float custom_parallax_sun_x;   // set by the addon: world direction towards the sun, 0 = none
  float custom_parallax_sun_y;
  float custom_parallax_sun_z;
  float custom_psychov_midtones;  // PsychoV: contrast around mid gray, 1 = neutral
  float custom_psychov_bleach;    // PsychoV: 0..1, cone bleaching
  // Rain puddles (puddles.hpp, puddles_mask)
  float custom_puddle_amount;  // 0..1, set by the addon: share of the wet level ground
  float custom_puddle_size;    // meters
  float custom_puddle_dry;     // 1 = no wetness, rain and snow under roofs
  float custom_puddle_debug;   // 1 = wetness, 2 = puddles, 3 = under cover, 4 = snow
  float custom_puddle_frame;   // set by the addon: 0..239, counts the puddle passes (presents of other windows don't)
  float custom_puddle_seconds;  // set by the addon: since the last puddle pass
  float custom_puddle_ripples;  // 0..1, set by the addon: strength of the rain drops' rings, 0 without rain
  float custom_puddle_time;     // set by the addon: seconds, 0..64 around and around
  float custom_snow_level;      // 0..1, set by the addon: how deep the snow lies
  float custom_parallax_height;  // 0..1, set by the addon: how much puddles and snow follow the relief, 0: not written
  float custom_water_waves;     // 0..1, how much the waves bend the water reflections
  float custom_water_sky;       // 0..1, the real sky in the water reflections instead of the environment map
  float custom_water_ripples;   // 0..1, set by the addon: strength of the rain drops' rings on water, 0 without rain
  float custom_pad_1;
  float custom_pad_2;
};

#ifdef __cplusplus
static_assert(sizeof(ShaderInjectData) % 16 == 0, "ShaderInjectData must be a multiple of 16 bytes");
#endif

#ifndef __cplusplus
#if ((__SHADER_TARGET_MAJOR == 5 && __SHADER_TARGET_MINOR >= 1) || __SHADER_TARGET_MAJOR >= 6)
cbuffer shader_injection : register(b13, space50) {
#elif (__SHADER_TARGET_MAJOR < 5) || ((__SHADER_TARGET_MAJOR == 5) && (__SHADER_TARGET_MINOR < 1))
cbuffer shader_injection : register(b13) {
#endif
  ShaderInjectData shader_injection : packoffset(c0);
}

#define RENODX_TONE_MAP_TYPE        shader_injection.tone_map_type
#define RENODX_PEAK_WHITE_NITS      shader_injection.peak_white_nits
#define RENODX_DIFFUSE_WHITE_NITS   shader_injection.diffuse_white_nits
#define RENODX_GRAPHICS_WHITE_NITS  shader_injection.graphics_white_nits
#define RENODX_TONE_MAP_EXPOSURE    shader_injection.tone_map_exposure
#define RENODX_TONE_MAP_HIGHLIGHTS  shader_injection.tone_map_highlights
#define RENODX_TONE_MAP_SHADOWS     shader_injection.tone_map_shadows
#define RENODX_TONE_MAP_CONTRAST    shader_injection.tone_map_contrast
#define RENODX_TONE_MAP_SATURATION  shader_injection.tone_map_saturation
#define RENODX_TONE_MAP_HIGHLIGHT_SATURATION shader_injection.tone_map_highlight_saturation
#define RENODX_TONE_MAP_BLOWOUT              shader_injection.tone_map_blowout
#define RENODX_TONE_MAP_FLARE                shader_injection.tone_map_flare
#define RENODX_TONE_MAP_HUE_CORRECTION       shader_injection.tone_map_hue_correction
#define RENODX_TONE_MAP_HUE_PROCESSOR        shader_injection.tone_map_hue_processor
#define RENODX_TONE_MAP_WORKING_COLOR_SPACE  shader_injection.tone_map_working_color_space
#define RENODX_TONE_MAP_CLAMP_COLOR_SPACE    shader_injection.tone_map_clamp_color_space
#define RENODX_TONE_MAP_CLAMP_PEAK           shader_injection.tone_map_clamp_peak
#define RENODX_RENO_DRT_TONE_MAP_METHOD      shader_injection.reno_drt_tone_map_method
#define RENODX_RENO_DRT_WHITE_CLIP           shader_injection.reno_drt_white_clip
#define RENODX_RENO_DRT_SCALING_METHOD       shader_injection.reno_drt_scaling_method
// RenoDRT's own hue shift stays off: the Hue Shift slider (CUSTOM_HUE_SHIFT) shifts the hue towards
// a soft per channel curve for every tone mapper, after tone mapping.
#define RENODX_TONE_MAP_HUE_SHIFT            0.f
#define RENODX_TONE_MAP_PER_CHANNEL          0.f  // per channel is a scaling method (RENO_DRT_SCALING_METHOD)

// The game's encoded values are displayed on a 2.2 screen, so 2.2 is the decode
// everywhere and no extra sRGB -> 2.2 correction is applied.
#define RENODX_GAMMA_CORRECTION              0.f  // GAMMA_CORRECTION_NONE
#define RENODX_INTERMEDIATE_ENCODING         2.f  // ENCODING_GAMMA_2_2
#define RENODX_SWAP_CHAIN_DECODING           2.f  // ENCODING_GAMMA_2_2
#define RENODX_SWAP_CHAIN_GAMMA_CORRECTION   0.f  // GAMMA_CORRECTION_NONE
#define RENODX_SWAP_CHAIN_CUSTOM_COLOR_SPACE shader_injection.swap_chain_custom_color_space
#define RENODX_SWAP_CHAIN_OUTPUT_PRESET      shader_injection.swap_chain_output_preset

#define CUSTOM_LUT_STRENGTH        shader_injection.custom_lut_strength
#define CUSTOM_BLACK_FLOOR_OFFSET  shader_injection.custom_black_floor_offset
#define CUSTOM_FILM_GRAIN          shader_injection.custom_film_grain
#define CUSTOM_RANDOM              shader_injection.custom_random
#define CUSTOM_BLOOM               shader_injection.custom_bloom
#define CUSTOM_BLOOM_SATURATION    shader_injection.custom_bloom_saturation
#define CUSTOM_BLOOM_THRESHOLD     shader_injection.custom_bloom_threshold
#define CUSTOM_BLOOM_KNEE          shader_injection.custom_bloom_knee
#define CUSTOM_AO_MODE             shader_injection.custom_ao_mode
#define CUSTOM_AO_QUALITY          shader_injection.custom_ao_quality
#define CUSTOM_AO_STRENGTH         shader_injection.custom_ao_strength
#define CUSTOM_AO_RADIUS           shader_injection.custom_ao_radius
#define CUSTOM_AO_THICKNESS        shader_injection.custom_ao_thickness
#define CUSTOM_AO_DEBUG            shader_injection.custom_ao_debug
#define CUSTOM_AO_BACKFACE_BOOST   shader_injection.custom_ao_backface_boost
#define CUSTOM_AO_SLOPE_COMP       shader_injection.custom_ao_slope_compensation
#define CUSTOM_AO_THICKNESS_MODE   shader_injection.custom_ao_thickness_mode
#define CUSTOM_AO_MULTI_BOUNCE     shader_injection.custom_ao_multi_bounce
#define CUSTOM_AO_BENT_NORMALS     shader_injection.custom_ao_bent_normals
#define CUSTOM_AO_SPECULAR_OCCLUSION shader_injection.custom_ao_specular_occlusion
#define CUSTOM_PARALLAX            shader_injection.custom_parallax
#define CUSTOM_PARALLAX_DEPTH      shader_injection.custom_parallax_depth
#define CUSTOM_PARALLAX_SHADOW     shader_injection.custom_parallax_shadow
#define CUSTOM_PARALLAX_HEIGHT     shader_injection.custom_parallax_height
#define CUSTOM_PUDDLE_AMOUNT       shader_injection.custom_puddle_amount
#define CUSTOM_PUDDLE_SIZE         shader_injection.custom_puddle_size
#define CUSTOM_PUDDLE_DRY          shader_injection.custom_puddle_dry
#define CUSTOM_PUDDLE_DEBUG        shader_injection.custom_puddle_debug
#define CUSTOM_PUDDLE_FRAME        shader_injection.custom_puddle_frame
#define CUSTOM_PUDDLE_SECONDS      shader_injection.custom_puddle_seconds
#define CUSTOM_PUDDLE_RIPPLES      shader_injection.custom_puddle_ripples
#define CUSTOM_PUDDLE_TIME         shader_injection.custom_puddle_time
#define CUSTOM_WATER_RIPPLES       shader_injection.custom_water_ripples
#define CUSTOM_SNOW_LEVEL          shader_injection.custom_snow_level
#define CUSTOM_PARALLAX_SUN        float3(shader_injection.custom_parallax_sun_x, shader_injection.custom_parallax_sun_y, shader_injection.custom_parallax_sun_z)
#define CUSTOM_BRDF_DIFFUSE        shader_injection.custom_brdf_diffuse
#define CUSTOM_BRDF_TERMINATOR     shader_injection.custom_brdf_smooth_terminator
#define CUSTOM_POINT_LIGHT_SPECULAR       shader_injection.custom_point_light_specular
#define CUSTOM_POINT_LIGHT_SPECULAR_SCOPE shader_injection.custom_point_light_specular_scope
#define CUSTOM_SSS                 shader_injection.custom_sss
#define CUSTOM_SSS_LENGTH          shader_injection.custom_sss_length
#define CUSTOM_SSS_THICKNESS       shader_injection.custom_sss_thickness
#define CUSTOM_SSS_STRENGTH        shader_injection.custom_sss_strength
#define CUSTOM_SSS_POINT_LIGHTS    shader_injection.custom_sss_point_lights
#define CUSTOM_SDR_DISPLAY         shader_injection.custom_sdr_display
#define CUSTOM_FRAME_INDEX         shader_injection.custom_frame_index
#define CUSTOM_FRAME_TIME_MS       shader_injection.custom_frame_time_ms
#define CUSTOM_MOTION_BLUR         shader_injection.custom_motion_blur
#define CUSTOM_MOTION_BLUR_SHUTTER shader_injection.custom_motion_blur_shutter
#define CUSTOM_MOTION_BLUR_SAMPLES shader_injection.custom_motion_blur_samples
#define CUSTOM_MOTION_BLUR_CAMERA  shader_injection.custom_motion_blur_camera
#define CUSTOM_MOTION_BLUR_OBJECT  shader_injection.custom_motion_blur_object
#define CUSTOM_BLOOM_RADIUS        shader_injection.custom_bloom_radius
#define CUSTOM_BLOOM_MODE          shader_injection.custom_bloom_mode
#define CUSTOM_HUE_SHIFT           shader_injection.custom_hue_shift
#define CUSTOM_HUE_SHIFT_WHITE     shader_injection.custom_hue_shift_white
#define CUSTOM_HUE_SHIFT_BRIGHTNESS shader_injection.custom_hue_shift_brightness
#define CUSTOM_PSYCHOV_MIDTONES    shader_injection.custom_psychov_midtones
#define CUSTOM_PSYCHOV_BLEACH      shader_injection.custom_psychov_bleach
#define CUSTOM_EYE_ADAPTATION      shader_injection.custom_eye_adaptation
#define CUSTOM_PRISM_HIGHLIGHT_DEFINITION shader_injection.custom_prism_highlight_definition
#define CUSTOM_PRISM_SHADOW_SOFTNESS      shader_injection.custom_prism_shadow_softness
#define CUSTOM_PRISM_CONTRAST_FUNCTION    shader_injection.custom_prism_contrast_function
#define CUSTOM_PRISM_SHOULDER             shader_injection.custom_prism_shoulder
#define CUSTOM_PRISM_COMPRESSION          shader_injection.custom_prism_compression
#define CUSTOM_PRISM_INPUT_GAMUT          shader_injection.custom_prism_input_gamut
#define CUSTOM_PRISM_OUTPUT_GAMUT         shader_injection.custom_prism_output_gamut
#define CUSTOM_PRISM_GAMUT_GUARD          shader_injection.custom_prism_gamut_guard
#define CUSTOM_PRISM_ANCHOR_IN            shader_injection.custom_prism_anchor_in
#define CUSTOM_PRISM_ANCHOR_OUT           shader_injection.custom_prism_anchor_out
#define CUSTOM_EYE_ADAPTATION_PREVIOUS shader_injection.custom_eye_adaptation_previous
#define CUSTOM_VIGNETTE            shader_injection.custom_vignette
#define CUSTOM_SKY_OCCLUSION       shader_injection.custom_sky_occlusion
#define CUSTOM_SKY_OCCLUSION_RANGE shader_injection.custom_sky_occlusion_range
#define CUSTOM_SKY_OCCLUSION_QUALITY shader_injection.custom_sky_occlusion_quality
#define CUSTOM_SHARPENING          shader_injection.custom_sharpening
#define CUSTOM_GI                  shader_injection.custom_gi
#define CUSTOM_GI_DEBUG            shader_injection.custom_gi_debug
#define CUSTOM_GI_STRENGTH         shader_injection.custom_gi_strength
#define CUSTOM_GI_RADIUS           shader_injection.custom_gi_radius
#define CUSTOM_GI_QUALITY          shader_injection.custom_gi_quality
#define CUSTOM_PUPIL_SCALE         shader_injection.custom_pupil_scale
#define CUSTOM_FOG_STRENGTH        shader_injection.custom_fog_strength
#define CUSTOM_FOG_HUE             shader_injection.custom_fog_hue
#define CUSTOM_SSR                 shader_injection.custom_ssr
#define CUSTOM_SSR_STRENGTH        shader_injection.custom_ssr_strength
#define CUSTOM_SSR_QUALITY         shader_injection.custom_ssr_quality
#define CUSTOM_SSR_MAX_ROUGHNESS   shader_injection.custom_ssr_max_roughness
#define CUSTOM_SSR_DEBUG           shader_injection.custom_ssr_debug
#define CUSTOM_SSR_FAST_ROUGH      shader_injection.custom_ssr_fast_rough
#define CUSTOM_WATER_REFLECTION_SHARPNESS shader_injection.custom_water_reflection_sharpness
#define CUSTOM_WATER_WAVES         shader_injection.custom_water_waves
#define CUSTOM_WATER_SKY           shader_injection.custom_water_sky
#define CUSTOM_SCENE_CAPTURE       shader_injection.custom_scene_capture
#define CUSTOM_PRISM_PRIMARIES     shader_injection.custom_prism_primaries
#define CUSTOM_BLOOM_GLARE         shader_injection.custom_bloom_glare
#define CUSTOM_BLOOM_GLARE_LENGTH  shader_injection.custom_bloom_glare_length
#define CUSTOM_PASS_0              shader_injection.custom_pass_0
#define CUSTOM_PASS_1              shader_injection.custom_pass_1
#define CUSTOM_PASS_2              shader_injection.custom_pass_2
#define CUSTOM_PASS_3              shader_injection.custom_pass_3
#define CUSTOM_PRISM_CUSTOM_VALID  shader_injection.custom_prism_custom_valid
#define CUSTOM_PRISM_MATRIX(name) float3x3(                                       \
    shader_injection.name##_0, shader_injection.name##_1, shader_injection.name##_2, \
    shader_injection.name##_3, shader_injection.name##_4, shader_injection.name##_5, \
    shader_injection.name##_6, shader_injection.name##_7, shader_injection.name##_8)

#include "../../shaders/renodx.hlsl"
#endif

#endif  // SRC_GAMES_FFXIV_SHARED_H_
