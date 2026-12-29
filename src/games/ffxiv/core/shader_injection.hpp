/*
 * The shader data (shared.h) pushed to the game's replaced shaders and the mod's passes (b13 /
 * space 50). The settings bind to it; the modules get a pointer through their Use().
 */

#pragma once

#include "../shared.h"

inline ShaderInjectData shader_injection;
