# FFXIV Evercold benchmark mod: handover notes

Port of `src/games/ffxiv` (`ffxiv-modernize`; first at "Water Sharpness default 75", after 1.11.1,
brought up to date on Dec 18, 2026 at "Performance page: review 10 fixes") to the
Evercold benchmark (`game\ffxiv_dx11.exe`, a build newer than the live 7.x game). Read
`../ffxiv/HANDOVER.md` first: the architecture, workflow and lessons there apply here too. This
file only lists what differs. Commits: `[mod:ffxivevercold] Summary`.

Releases work like the FFXIV mod's (see its handover): rename `## Unreleased` in the CHANGELOG to
the version, push, then create the release by hand on GitHub with the tag `ffxivevercold-vX.Y.Z`
and the target branch `ffxivevercold`. The tag starts `.github/workflows/release-ffxivevercold.yml`
(on this branch), which attaches `renodx-ffxivevercold.addon64` / `.pdb` and writes the notes.

## Keeping up with the FFXIV mod

The branch `ffxivevercold` merges `ffxiv-modernize` (no rebase, no force push). The mod folder is
then rebuilt from `src/games/ffxiv` and the Evercold delta applied again:
- copied from the previous Evercold folder: the fog shaders, `Composite_0x82A522E3`,
  `shader_types.hpp`, the generated folders and headers (`suns`, `point_lights`, `irises`,
  `ao_masks`) and the three generator scripts, as long as the FFXIV mod didn't change their 7.x
  counterparts (otherwise port the change);
- three-way merged (`git merge-file new base evercold`): `composite.hpp`, `gi.hpp`,
  `gi_common.hlsli`, `pupils.hpp`, `scene_color.hpp`, `sky_occlusion.hpp`, `ssr.hpp`,
  `ssr_sample.hlsli`; changes to the 7.x composite are ported to `Composite_0x82A522E3` by hand;
- by hand in `addon.cpp`: the hashes in the table below, the generated suns and the
  `shader_types::Bind` calls in the light / mask / iris / composite registrations,
  `shader_types::Use`, the Performance page's sun list; `previous_positions.hpp` reads the view
  positions at `composite::VIEW_POSITION_SLOT`; tag prefix and labels (`update_check.hpp`,
  `info_page.hpp`, log prefixes).
The changes of the 7.x mod that are not Evercold specific land in both by the merge.

## Profiling (Dec 18, 2026)

The Performance page splits the sky occlusion (Sky: Build / Clear + Scatter / Downsample / Horizon
Search, scopes in `sky_occlusion.hpp`) and CORTAO's main pass (AO: CORTAO Main, `ao_full.hpp`)
into their own rows (Melchior's sky occlusion concept, step 0). The same for the screen space
reflections (SSR: Hi-Z / Trace / Resolve / Temporal / Blur, scopes in `ssr.hpp`; `addon.cpp` has no
SSR scope of its own). Only here, not in the FFXIV mod yet:
`performance.hpp`, `addon.cpp` (`OnAoMainPassDrawn` has no scopes of its own), `ao_full.hpp` and
`sky_occlusion.hpp` differ from it by these lines. Baseline runs (3440x1440 native, FSR 4 as AA,
CORTAO Full, everything on): mod passes 3.86 ms of a 12.35 ms GPU frame; sky occlusion ~0.8 ms
(0.63 ms own row + 0.18 ms in CORTAO's main pass); point light contact shadows 0.08 ms.

Steps 1, 2 and 5A of the concept (merged into `ffxivevercold` after the runs below):
- `ao_cortao_main.hlsli` SkyOcclusion: returns at once when every ray hit (the result equals the
  occlusion then), the top left pixel of a 2x2 block takes its own half res texel without loading
  the others (its depth is the center depth), only the open rays are visited (firstbitlow), the
  ray directions are a table, one matrix for tangent -> world, `AzimuthEighths` (polynomial, max
  error 0.0025 of a 45 degree bin) instead of atan2.
- `sky_occlusion_scatter`: every thread loads one texel and computes only its height, the blocks'
  maxima in group shared memory (ties: earlier in row order, like the serial loop), one write per
  block; far map writes only within 34 far texels of the near map's edge or outside it (the
  search reads the far map only outside the near map, the coarsest mip is 32 texels), none when
  the far map is the near map's size (range <= 120 m: no clear, no mips either); tiles whose
  corners at depth 0 and 1 lie outside the far map load nothing. No early return before the group
  syncs (fxc).
- `sky_occlusion_downsample`: mips 1-5 in one pass (16x16 threads per 32x32 texels of mip 0),
  one dispatch per map instead of 5.
- `sky_occlusion_search.hlsli`: sky data loaded once per pixel (SkySearch), the mip from the step's
  exponent (no log2 per step), the far uv only when the near map misses; the horizons pass turns its
  first direction by 45 degrees instead of 8 sincos.
Exact apart from float rounding (matrix order, the azimuth polynomial, the rotated directions).
Measured (Dec 18, GI and SSR on High, same settings both runs): character creation (still scene)
GPU frame 13.14 -> 12.64 ms, Clear + Scatter 0.93 -> 0.48, Downsample 0.028 -> 0.016, CORTAO
main 1.15 -> 1.08; benchmark average Scatter + Downsample + Search 0.665 -> 0.461 ms, CORTAO main
-0.03 ms, score 13509 -> 13735. No visible difference (AO debug view, buildings of the character
creation background). Horizon Search unchanged (0.14-0.19 ms).

Scatter as 2x2 gathers (branch `ffxivevercold-skyopt`, unmeasured): every thread gathers a quad
(sampler at s15, the slot bloom uses too; samplers are not in ComputeBackup), groups cover 16x16
texels, blocks of 2 are the thread's quad, blocks of 4 and 8 reduce over 2x2 / 4x4 threads (two
group sync rounds instead of three), blocks of 1 write all four texels. Same winners as the serial
loop (ties included, checked against a Python model of both). Assumes square cascades a multiple of
16 texels wide (the game's are powers of two).

SSR profiling (Dec 18, two paused scenes with rough reflective ground, 3440x1440, SSR High): SSR
2.11 / 2.59 ms; Hi-Z 0.07, Trace 0.73-0.83, Resolve 0.38-0.49, Temporal 0.35-0.44, Blur 0.59-0.77.
The full res passes (resolve, temporal, blur) are about 65 %.
Blur in group shared memory (branch `ffxivevercold-ssropt`, unmeasured): each 8x8 group loads its
tile plus the taps' border (1 pixel in pass A, 3 in pass B) once, with the color already
compressed (pass A) and the normal decoded; the taps read group shared memory instead of 27
texture loads per pixel. Outside the screen counts as no reflection (roughness -1), which the
taps skip like the bounds check did. Same math, same result.
Measured (full benchmark run): Blur 0.463 -> 0.502 ms, slower: every group loaded its whole tile
(196 texels x 3 textures in pass B), also where no pixel is blurred (sky, no or mirror
reflections), which the old shader left after two loads. Now such groups skip the tile (a group
wide flag first). Measured per benchmark section: section 1 Blur 0.411 -> 0.363, section 2
(124-210 s) 0.496 -> 0.518; about even over the run, slower where it matters. Reverted to the
original blur: the texture cache already serves its neighbor loads (commits 82914964, 814ebc1b).
Resolve and temporal (unmeasured): each full res output is written once (both cleared their two
float4 targets first, then wrote them again), and the temporal pass fetches the virtual image's
history only where it counts (roughness below 0.5, or no history of the surface itself; above,
the blend took the surface alone anyway). Same result.
Measured: noise (Resolve -5 / -1 %, Temporal +3 / +1 %). But temporal and blur cost about the same
in light and heavy sections (Temporal 0.28-0.34, Blur 0.41-0.58 ms) while the trace grows 4.5x:
their cost was the pixels without a reflection, copied through three full res targets.
Tile classification (unmeasured): ssr_resolve marks 8x8 tiles with a reflection surface (all in a
debug view) in an r8_uint texture per history pair (cleared first); temporal, blur A and blur B
skip unmarked tiles entirely, the composite reads the mark at t22 (ssr_sample.hlsli), and the
temporal pass treats a history texel of a tile unmarked last frame as 0 with count 0, its value
before. Same result.
Measured (benchmark, same sections as v0): section 1 Temporal 0.277 -> 0.065, Blur 0.411 -> 0.170
(GPU frame -0.29 ms); section 2 Temporal 0.284 -> 0.173, Blur 0.486 -> 0.335 (-0.18 ms); score
13940 -> 14209. Background composite unchanged or slightly faster. Visuals still to be checked in
the main mod (no clean mirrors in the benchmark).
Melchior's review (Dec 19): bit-identical on all normal and debug paths, history and tile marks
always of the same frame, no reader of stale data in unmarked tiles, no slot collisions. Applied:
the blur writes each pixel once, and the temporal pass binds last frame's count and tile marks
only together with the history. Not applied: one tile store per group in the resolve (needs a
group sync before its early returns). His further ideas, in order: tiles marked already in the
Hi-Z build so resolve and trace skip empty tiles too (exact); rough rays with fewer trace
iterations and range, and stopping at Hi-Z level 1 (both change the look slightly); a branchless
DDA loop and one hardware trilinear fetch for rough hits (the latter changes the look slightly).
Tiles from the Hi-Z build (his first idea, unmeasured): ssr_hiz_build marks the tiles with a
surface smoother than the max roughness (a superset of what SsrLoadSurface accepts; all in a debug
view), cleared before it. The trace skips texels whose traced pixel lies in an unmarked tile (no
writes), the resolve skips unmarked tiles and rays from them (before: no surface there, so no
ray), and the temporal and blur taps skip unmarked tiles before reading resolved_surface (before:
-1 there, skipped the same). Same result.
Measured: section 1 SSR 0.562 -> 0.459 ms (Resolve 0.138 -> 0.066, Trace 0.147 -> 0.122), but
Hi-Z 0.042 -> 0.077 (section 2: 0.054 -> 0.108, eating most of the gain there): one tile store per
surface pixel. Now gathered per group (2x2 tiles in group shared memory, one store each):
measured unchanged (0.078 / 0.110), so not the stores. The G-buffer 1 load sat behind the surface
test (waiting on the first load); now both load up front; unmeasured.

## Sources

Dec 2026 (benchmark release day): DevKit traces of the benchmark scenes, character select and
character creation (two small frames), and a full shader dump (fxc disassembly of every shader,
3Dmigoto HLSL where it decompiled). `scripts/compare_hashes.py` on the dump: every hooked hash of
the game is present except the ones in the table below.

## Shader map (game 7.x -> Evercold)

| Pass | Game (7.x) | Evercold | Notes |
|---|---|---|---|
| Tone map, LUT, bloom, vignette, scene copies, AO, velocity, eye adaptation, water reflections, letterbox | | same | identical bytecode |
| Background composite | 0x3ED01E99 | 0x82A522E3 | textures one register lower (LightDiffuse t2, GBuffer t4..t8, ViewPosition t9); g_ShaderTypeParameter is the constant buffer b3, g_BGAmbientParameter b4 |
| SSR normal buffer | 0x9BDF8B36 | 0x846FACE3 | not hooked |
| SSR specular weight | 0xDA88B885 | 0xB4575E95 | skipped while the mod's SSR ran; the rest of the chain is identical |
| Fog | 0x57A9C406 | 0xD636BE93 | new t4 G-buffer 1: pixels with bit 7 of its alpha get no fog (output 0) |
| Fog, second variant | 0xDB1A07BF | 0xE2DE11FC | depth clamped to cFogParam[5].w before the sky test |
| Shadowed suns | 0x9DC59665, 0xEEB01C17, 0xEFF706B6, 0xABA675C4, 0x5FA9D33C, 0x0E4B9506, 0x71EEC21F, 0x6A2EEAD2 | 0x3ED41389, 0x98E47D50, 0xDACFF6E2, 0x2763B979, 0xAFF6A43C, 0x13430823, 0xFE76CE71, 0x587224A7 | G-buffer 1/2 at t3/t4, generated (`suns/`) |
| Lights, shadowless suns, AO masks, irises | | all new hashes | regenerated from the dump |

## g_ShaderTypeParameter as a constant buffer

The material table (256 x 128 bytes, indexed by G-buffer 0 .w * 255 * 8 rows) was a structured
buffer at t2 in 7.x. Evercold binds it as a constant buffer (lights b2 or b4, irises b4, AO masks
b2, composite b3) read with a dynamic index. fxc compiles an integer read of a dynamically indexed
cbuffer into a select chain over all rows (thousands of instructions, uint fields read as 0), the
same problem as the composite's g_AmbientParamArray in the game. So:

- `scripts/asm_to_hlsl.py` declares such a cbuffer as `StructuredBuffer<float4> cbN` at the slot in
  `CBUFFER_ROWS_SLOTS` (g_ShaderTypeParameter t30, g_AmbientParamArray t20); the translated
  `cbN[row]` reads stay as they are.
- `shader_types.hpp` copies the bound constant buffer into that structured buffer before a draw of
  a replaced shader (`Bind(cmd_list, cb_slot)`), once per frame per buffer and offset (it assumes
  the table doesn't change within a frame), and binds it at PS t30. The generated tables carry each
  shader's cbuffer register (`shader_types::GeneratedShader`, 255 = none).
- The composite's g_AmbientParamArray is copied whole (header + 64 probes of 12 rows) to t20 by
  `composite.hpp`; the header (probe count, sky SH) is read from the cbuffer itself. The SSR result
  is bound at t21 like in the FFXIV mod.

## Generated shaders

- `scripts/generate_point_lights.py`: lights and the shadowless suns (G-buffer 1 at t2 or t4,
  `OnSunLightDraw<2u>` / `<4u>`; 7.x had t3/t5).
- `scripts/generate_from_asm.py`: new family `suns` (shadowed suns: shadow mask + light param, 2
  outputs). `PatchSun` finds N.L (`rNL.z = saturate(dot(n, g_LightParam.m_Direction))` after
  `rNL.xy = shadow^2`), multiplies the contact shadow squared into the shadow terms there, computes
  the diffuse BRDF factor and replaces `nl.xxx * nl.zzz` with it. The fake specular lights stay as
  the game draws them (the 7.x hand ports only refactored them).
- Irises: 112 variants (7.x: 56), the selector catches more of them.

## Tested

Dec 12, 2026, by the user: character creation and all benchmark scenes, every feature on, no
errors in the ReShade log, sky occlusion finds the camera constants and all 5 sun cascades. SSR only
checked in its debug view (the benchmark's camera moves too fast for a closer look; the character
screens have no reflective surfaces).

Cost: benchmark score at "Maximum" settings, 2440x1440, DLSS: 19784 without the addon, 14664 with
every feature on (CORTAO at the highest quality, sky occlusion range 1024, GI, SSR, contact
shadows with point lights, motion blur), about 26 % less.

Worth a look later: the new compute passes after the AO (0x75A6E37C, 0x781D2760, 0xE1C6AFE8,
0xF0BDDC11, 0x9E2757AD, 0x631C5F2F) and 0x12E37F9E, which draws into the AO output; no visible
problem with the mod's AO so far.
