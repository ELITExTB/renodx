#ifndef SRC_GAMES_WHEREWINDSMEET_SHARED_H_
#define SRC_GAMES_WHEREWINDSMEET_SHARED_H_

// Must be 32bit aligned, should be 4x32 (pad the end when adding fields).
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
  float custom_hue_shift;
  float custom_ao_mode;
  float custom_ao_strength;

  float custom_ao_radius;
  float custom_ao_debug;
  float custom_padding_0;
  float custom_padding_1;
};

#ifndef __cplusplus
cbuffer shader_injection : register(b13, space50) {
  ShaderInjectData shader_injection : packoffset(c0);
}

#define RENODX_PEAK_WHITE_NITS     shader_injection.peak_white_nits
#define RENODX_DIFFUSE_WHITE_NITS  shader_injection.diffuse_white_nits
#define RENODX_GRAPHICS_WHITE_NITS shader_injection.graphics_white_nits
#define RENODX_TONE_MAP_TYPE       shader_injection.tone_map_type
#define RENODX_TONE_MAP_EXPOSURE   shader_injection.tone_map_exposure
#define RENODX_TONE_MAP_HIGHLIGHTS shader_injection.tone_map_highlights
#define RENODX_TONE_MAP_SHADOWS    shader_injection.tone_map_shadows
#define RENODX_TONE_MAP_CONTRAST   shader_injection.tone_map_contrast
#define RENODX_TONE_MAP_SATURATION shader_injection.tone_map_saturation
#define CUSTOM_HUE_SHIFT           shader_injection.custom_hue_shift
#define CUSTOM_AO_MODE             shader_injection.custom_ao_mode
#define CUSTOM_AO_STRENGTH         shader_injection.custom_ao_strength
#define CUSTOM_AO_RADIUS           shader_injection.custom_ao_radius
#define CUSTOM_AO_DEBUG            shader_injection.custom_ao_debug

#include "../../shaders/renodx.hlsl"

#endif

#endif  // SRC_GAMES_WHEREWINDSMEET_SHARED_H_
