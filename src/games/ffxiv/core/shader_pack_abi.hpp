// Versions of the external shader packs (renodx\*.pak), shown as "v<ABI>.<pack version>".
// Written by scripts/shader_pack.py --new-abi, see there when to raise which.
#pragma once

#include <cstddef>
#include <cstdint>

#include "../shared.h"

namespace shader_pack {

struct PackType {
  uint32_t id;
  uint32_t abi_version;   // the add-on only loads packs built for it
  uint32_t pack_version;  // of the packs built from this source, older ones with the same ABI still work
};

// Below each pack the fields its shaders read. One moved (a new field before it) or changed: existing packs
// would read wrong values. Add new fields after these, or run scripts/shader_pack.py --new-abi for the packs
// --check names and rebuild them.

// ffxiv-materials.pak
inline constexpr PackType MATERIALS_PACK = {.id = 1u, .abi_version = 2u, .pack_version = 1u};
static_assert(offsetof(ShaderInjectData, custom_pupil_scale) == 200u, "moved: materials packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_ao_multi_bounce) == 512u, "moved: materials packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_ao_bent_normals) == 524u, "moved: materials packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_ao_specular_occlusion) == 528u, "moved: materials packs would read it wrong, see above");

// ffxiv-point-lights.pak
inline constexpr PackType POINT_LIGHTS_PACK = {.id = 2u, .abi_version = 2u, .pack_version = 1u};
static_assert(offsetof(ShaderInjectData, custom_brdf_diffuse) == 124u, "moved: point-lights packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_brdf_smooth_terminator) == 128u, "moved: point-lights packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_sss) == 132u, "moved: point-lights packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_sss_length) == 136u, "moved: point-lights packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_sss_thickness) == 140u, "moved: point-lights packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_sss_strength) == 144u, "moved: point-lights packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_sss_point_lights) == 148u, "moved: point-lights packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_frame_index) == 156u, "moved: point-lights packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_ssr_max_roughness) == 296u, "moved: point-lights packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_point_light_specular) == 516u, "moved: point-lights packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_point_light_specular_scope) == 520u, "moved: point-lights packs would read it wrong, see above");

// ffxiv-parallax.pak
inline constexpr PackType PARALLAX_PACK = {.id = 3u, .abi_version = 2u, .pack_version = 1u};
static_assert(offsetof(ShaderInjectData, custom_parallax) == 532u, "moved: parallax packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_parallax_depth) == 536u, "moved: parallax packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_parallax_shadow) == 540u, "moved: parallax packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_parallax_sun_x) == 544u, "moved: parallax packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_parallax_sun_y) == 548u, "moved: parallax packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_parallax_sun_z) == 552u, "moved: parallax packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_parallax_height) == 600u, "moved: parallax packs would read it wrong, see above");

}  // namespace shader_pack
