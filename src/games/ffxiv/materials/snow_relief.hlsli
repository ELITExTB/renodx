#ifndef SRC_GAMES_FFXIV_MATERIALS_SNOW_RELIEF_HLSLI_
#define SRC_GAMES_FFXIV_MATERIALS_SNOW_RELIEF_HLSLI_

#include "../shared.h"

// 0..1: how much of the structure below still shows on a closed snow cover (Follow Relief): all of it on a thin one,
// none on the thickest. level: how deep the snow lies, as CUSTOM_SNOW_LEVEL.
float SnowRelief(float level) {
  return CUSTOM_PARALLAX_HEIGHT * saturate(2.f - 2.f * level);
}

#endif  // SRC_GAMES_FFXIV_MATERIALS_SNOW_RELIEF_HLSLI_
