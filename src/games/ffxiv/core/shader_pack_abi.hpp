// Versions of the external shader packs (renodx\*.pak), shown as "v<ABI>.<pack version>".
// The list is written by scripts/shader_pack.py --new-abi, see there when to raise which.
#pragma once

#include <cstddef>
#include <cstdint>

#include "../shared.h"

namespace shader_pack {

// The add-on only loads packs built for its ABI.
inline constexpr uint32_t kAbiVersion = 1u;
// Of the packs built from this source. Older ones with the same ABI still work.
inline constexpr uint32_t kPackVersion = 2u;

// The fields the pack shaders read. One moved (a new field before it) or changed: existing packs
// would read wrong values. Add new fields after these, or run scripts/shader_pack.py --new-abi and
// rebuild the packs.
static_assert(offsetof(ShaderInjectData, custom_brdf_diffuse) == 124u, "moved: packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_brdf_smooth_terminator) == 128u, "moved: packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_sss) == 132u, "moved: packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_sss_length) == 136u, "moved: packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_sss_thickness) == 140u, "moved: packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_sss_strength) == 144u, "moved: packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_sss_point_lights) == 148u, "moved: packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_frame_index) == 156u, "moved: packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_pupil_scale) == 200u, "moved: packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_ssr_max_roughness) == 296u, "moved: packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_ao_multi_bounce) == 512u, "moved: packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_point_light_specular) == 516u, "moved: packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_point_light_specular_scope) == 520u, "moved: packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_ao_bent_normals) == 524u, "moved: packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_ao_specular_occlusion) == 528u, "moved: packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_parallax) == 532u, "moved: packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_parallax_depth) == 536u, "moved: packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_parallax_shadow) == 540u, "moved: packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_parallax_sun_x) == 544u, "moved: packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_parallax_sun_y) == 548u, "moved: packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_parallax_sun_z) == 552u, "moved: packs would read it wrong, see above");
static_assert(offsetof(ShaderInjectData, custom_parallax_height) == 600u,
              "moved: packs would read it wrong, see above");

}  // namespace shader_pack
