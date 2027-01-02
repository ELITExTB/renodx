# Known FFXIV shaders

The game's shaders this mod hooks, replaces or relies on, by area, with what they do. Hashes are
the DevKit's CRC32 (the dump's file names). `scripts/index_shaders.py` reads this table into the
`role` column of `shaders_index.csv`, so keep one shader per row and the hash in the first column.

Mod column: **replaced** (own HLSL), **hooked** (callbacks on its draw), **skipped** (draw dropped
while the mod's version runs), **known** (traced or read, not touched).

Generated families are not listed one by one; the index tags them from their source files:
point lights (`lighting/point_lights.hpp`, about 1400), iris shaders (`materials/irises.hpp`), AO masks
(`ao/ao_masks.hpp`), rain with its splashes (`materials/rain.hpp`) and snow (`materials/snow.hpp`), see `scripts/generate_point_lights.py` and `scripts/generate_from_asm.py`.
The materials (`scripts/build_material_pack.py`) and the parallax materials
(`scripts/build_parallax_pack.py`) are tagged from the packs in `build/Release/renodx`.

| Hash | Type | Area | Role | Mod |
|---|---|---|---|---|
| 0xB88AE7DF | cs | AO | game's XeGTAO main pass, half res (`AO_0xB88AE7DF`) | replaced |
| 0x595895C7 | cs | AO | AO temporal pass; velocity, depths and the AO output (u7) captured here | hooked |
| 0x18A005E9 | ps | AO | full res view depth / normal z after the AO chain (also the character preview) | hooked |
| 0x7E61645C | cs | AO | AO spatial denoise (XeGTAO DenoisePass) | known |
| 0xD80B1E5E | cs | AO | AO spatial denoise (XeGTAO DenoisePass) | known |
| 0x00CC1862 | ps | AO | example object shader reading the AO (`g_SamplerOcclusion`, Nov 2026 dump) | replaced |
| 0x9DC59665 | ps | Sun | sun, opaque, 3 fake specular lights (main, `SunLightMain`) | replaced |
| 0xEEB01C17 | ps | Sun | sun, opaque, 2 fake specular lights (`SunLightMain`) | replaced |
| 0xEFF706B6 | ps | Sun | sun, opaque, 1 fake specular light (`SunLightFakeSpecular`) | replaced |
| 0xABA675C4 | ps | Sun | sun, semi transparent layer (`SunLight`) | replaced |
| 0x5FA9D33C | ps | Sun | sun, underwater (`SunLightUnderwater`) | replaced |
| 0x0E4B9506 | ps | Sun | sun, underwater, 1 fake specular light | replaced |
| 0x71EEC21F | ps | Sun | sun, underwater, 2 fake specular lights | replaced |
| 0x6A2EEAD2 | ps | Sun | sun, underwater, 3 fake specular lights | replaced |
| 0x7C37C5A0 | ps | Sun | sun without fake specular, not underwater | known |
| 0xFDA965B0 | ps | Shadows | cloud shadow map (3x 256x256) | known |
| 0xAB9227D4 | ps | Shadows | shadowed light variant (mask), flicker case in HANDOVER | replaced |
| 0x42CB8C43 | ps | Lights | stencil marker before the point lights (writes 0, no color writes) | known |
| 0x7A648F90 | ps | Skin | subsurface light diffuse (`g_SamplerSubsurfaceKernel`) | known |
| 0x9A9F3429 | ps | Skin | subsurface light diffuse | known |
| 0xADE72072 | ps | Sun | sky visibility (G-buffer 3 .z, faded in by distance), right before the sun light (`SkyVisibility`) | replaced |
| 0x3ED01E99 | ps | Composite | background composite (cubemap + SH + AO, fullscreen, twice per frame) | replaced (A/B) |
| 0x57A9C406 | ps | Fog | fullscreen fog (vs 0x9A5C99E7) | replaced |
| 0xDB1A07BF | ps | Fog | fullscreen fog variant (no sky texture / volume map) | replaced |
| 0x2C139559 | cs | Fog | sun shadow volume (240x96x128) from the cascades and last frame's volume, right before the fog, for Light Shafts | hooked |
| 0xDF1B2974 | cs | Fog | blurs the sun shadow volume into the one kept for the next frame | known |
| 0x1A231D9C | cs | Fog | adds the sun shadow volume up for the fog; ran in none of 54 traces | known |
| 0x9A5C99E7 | vs | Fog | fog's vertex shader | known |
| 0xBA613B73 | ps | Fog | sky color target the fog reads (t1), drawn once more for Water Sky | hooked |
| 0xBAB25431 | ps | Fog | sky color with two textures (transitions, in no trace) | hooked |
| 0xFDB2F4FC | ps | Sky | one color in place of the sky (fog, blizzard, some snow; also houses and under water) | known |
| 0xE68709DB | ps | Sky | stars: the field with the milky way, drawn once more for Water Sky | hooked |
| 0x0B9870BB | ps | Sky | stars: sprites, drawn once more for Water Sky | hooked |
| 0x7DAFDD73 | ps | Sky | stars: bright sprites, drawn once more for Water Sky | hooked |
| 0x3B62A394 | ps | Sky | moon with its phase, a quad on the screen | known |
| 0x1F6933D8 | ps | Sky | clouds, drawn once more for Water Sky | hooked |
| 0x3142D05D | ps | Sky | clouds with two textures (in no trace) | hooked |
| 0x94CB17DE | ps | Sky | clouds near the horizon, drawn once more for Water Sky | hooked |
| 0xE58E40CD | ps | Sky | clouds near the horizon with two textures (in no trace) | hooked |
| 0x9BDF8B36 | ps | SSR | normal + roughness buffer for the game's SSR (water reads it) | known |
| 0xDA88B885 | ps | SSR | game SSR: specular weight | skipped |
| 0xD6B8B50C | ps | SSR | game SSR: Hi-Z trace | skipped |
| 0x3F769FD2 | ps | SSR | game SSR: blur (mips) | skipped |
| 0x1EEB542F | ps | SSR | game SSR: blur (mips) | skipped |
| 0x047B47EE | ps | SSR | game SSR: clear | known |
| 0xBE761260 | ps | SSR | game SSR: resolve by roughness | skipped |
| 0x79367196 | ps | SSR | game SSR: blend onto the scene | skipped |
| 0x5F3C7F36 | ps | Water | water reflection mask (depth test against Hi-Z), the mod's with Water Sky (`WaterReflectionMask`) | replaced |
| 0x5901A900 | ps | Water | water reflection trace, 64 steps (`WaterReflectionTrace`) | replaced |
| 0xC7460E51 | ps | Water | water reflection trace, 32 steps (lower setting) | replaced |
| 0x9A2EEC52 | ps | Water | water reflection blur, reads the full trace with Water Full Resolution | hooked |
| 0x264796FF | ps | Water | water reflection blur | known |
| 0x8DBE0BBF | ps | Water | water reflection mix of trace and blur (`WaterReflectionMix`) | replaced |
| 0xC2857DD3 | ps | Water | tessellated water surface reading the reflection map | known |
| 0x3F7A2BBE | ps | Water | water into the second G-buffer (normal with waves, roughness 0.3) and its depth, tessellated | hooked |
| 0x700EF5F3 | ps | Water | water into the second G-buffer | hooked |
| 0xED8BD360 | ps | Water | water into the second G-buffer | hooked |
| 0x00BFBD4A | ps | Water | water into the second G-buffer | hooked |
| 0x99842DEF | ps | Water | water into the second G-buffer | hooked |
| 0x5DD5F428 | ps | Water | water into the second G-buffer | hooked |
| 0xC47369C6 | ps | Water | depth copy, three a frame: the scene twice, then the scene with the water (water map of the rain puddles) | hooked |
| 0x5E653A7C | ps | Water | water surface | replaced |
| 0xA6445174 | ps | VFX | Black Mage fire orbs (instance blend state) | known |
| 0xAFEEED16 | ps | VFX | VFX clamping its premultiplied color per channel | known |
| 0xD7CC9D75 | ps | VFX | VFX clamping its premultiplied color per channel | known |
| 0x1E9355EB | ps | G-buffer | last draw into the G-buffer: grass, normal and shader type 224 where the stencil marks it | known |
| 0x2AB38C0F | ps | Weather | the game's roof map for rain, snow and falling leaves (256x256, `g_RoofParameter`), drawn only then | known |
| 0x12373D33 | ps | Weather | the game's roof map | known |
| 0x41B9A04F | ps | Weather | the game's roof map | known |
| 0x041087D6 | vs | Weather | rain (36 draws of 1200 vertices, ps 0x26F22F79) | known |
| 0x57990E4C | vs | Weather | snow flakes, blizzards too (10 to 45 draws of 100 to 1000 instances, ps 0xD2CCFFD1) | known |
| 0x3D589EAB | vs | Weather | falling leaves (21 to 34 draws of 1 or 2 instances) and the weather of a cutscene (9 draws of 700), ps 0xF0646FCC: like the flakes, but with the sun's shadows | known |
| 0x21A32293 | vs | Weather | splashes of the rain on the ground (ps 0x42925445 rings, 0x4336CDBF) | known |
| 0x4C699FFE | cs | Motion | velocity buffer (full res), first pass after the G-buffer (rain puddles behind it) | hooked |
| 0x56524F7F | ps | Depth of field | half res view depth, closest of four, packed into two 8 bit channels; the cutscenes' blur strength reads it | hooked |
| 0x8B24E473 | ps | Depth of field | cutscenes: color with the blur strength in the alpha (0.5 sharp) (`DofCutsceneCoc`) | replaced |
| 0xDAF7FF4C | ps | Depth of field | cutscenes: near / far split, quarter res | hooked |
| 0xA844A267 | ps | Depth of field | cutscenes: far blur, 4 taps (a plain filter, also seen without the near / far split) | hooked |
| 0xBE150F02 | ps | Depth of field | cutscenes: near blur, 16 taps | hooked |
| 0xD6180E59 | ps | Depth of field | cutscenes: composite (`DofComposite`) | replaced |
| 0x5230A842 | ps | Depth of field | cutscenes: composite, far only (`DofComposite`) | replaced |
| 0x0AE6FB29 | ps | Depth of field | group pose: color and signed blur strength, focus from the lens, also manual (`DofPhotoCoc`) | replaced |
| 0x69DE11C5 | ps | Depth of field | group pose: the same with near and far ranges, in no trace (`DofPhotoCoc`) | replaced |
| 0xEFA7BAF7 | ps | Depth of field | group pose: half res, temporal | hooked |
| 0x0A5FD916 | ps | Depth of field | group pose: near / far split, quarter res | hooked |
| 0x09783F01 | ps | Depth of field | group pose: blur, 16 taps, runs four times | hooked |
| 0xED812255 | ps | Depth of field | group pose: blur back to a quarter, runs twice | hooked |
| 0xBBC81D3A | ps | Depth of field | group pose: composite (`DofComposite`) | replaced |
| 0x7958ED61 | ps | Depth of field | group pose: composite, far only (`DofComposite`) | replaced |
| 0xD3925C06 | ps | Exposure | luminance chain 64x64 (harmonic mean of 1 / (L + 0.1)) | known |
| 0xC89A4238 | ps | Exposure | luminance chain 16x4 | known |
| 0xCC67540A | ps | Exposure | luminance chain 1x1 | known |
| 0xB5910EBC | ps | Exposure | eye adaptation 1x1 (`cAdaptLumParam`; Auto Exposure, pupils readback) | replaced |
| 0x7F65DAF2 | ps | Bloom | adaptation for the bloom chain | known |
| 0xD31DE90F | ps | Bloom | bright pass, half res in, quarter res out, sqrt encoded (`BloomBrightPass`) | replaced |
| 0xBF06786C | ps | Bloom | game bloom blur | known |
| 0x5E42F039 | ps | Bloom | game bloom blur, eighth res, runs twice | known |
| 0xFE5B6B3E | vs | Bloom | bloom pass 1 (radius) | replaced |
| 0x9B242D09 | vs | Bloom | bloom pass 2 (radius) | replaced |
| 0x1E38C801 | ps | Bloom | bloom merge, quarter res (`BloomMerge`, the mod's pyramid at t20) | replaced |
| 0x5A8C9B6B | ps | Bloom | bloom scale, half res | known |
| 0x749A1AA3 | ps | Bloom | bloom composite onto the scene color | hooked |
| 0x85E777EF | ps | Tone map | tone map: exposure, luminance LUT (`Tonemap`: the mod's HDR tone mapping) | replaced |
| 0xF8F57F0A | ps | Tone map | saturate copy, the SDR clip (`PostTonemapPreLUT`) | replaced |
| 0x1F264D17 | ps | Tone map | LUT + color filters (`LUT`) | replaced |
| 0xF6E81A1B | ps | Output | fullscreen gamma + filter LUT (`FullscreenGammaCorrection`) | replaced |
| 0xCDC56365 | ps | Output | vignette mask (`Vignette`) | replaced |
| 0xCFE32FFF | cs | Output | copy of the scene to the DLSS / back buffer path | known |
| 0x6CFFD968 | ps | Output | scene copy into the back buffer (with DLSS) | hooked |
| 0xB0CE42B9 | ps | Output | scene copy into the back buffer (without DLSS); also a bloom downsample | hooked |
| 0x712EB335 | ps | Output | vignette composite into the back buffer (once per frame) | hooked |
| 0xF902BB07 | ps | Output | generic sprite shader: cutscene letterbox bars, before the UI | known |
| 0xFF7197B3 | vs | Output | sprite shader's vertex shader | known |
| 0xE66DAE4E | ps | UI | UI | known |
