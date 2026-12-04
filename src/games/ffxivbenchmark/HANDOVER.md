# FFXIV Dawntrail benchmark mod: handover notes

Port of `src/games/ffxiv` (release 1.6.0 state) to the Dawntrail benchmark ("FFXIV Dawntrail
Benchmark v2.0", `game\ffxiv_dx11.exe`, game build 7.0). Read `../ffxiv/HANDOVER.md` first: the
architecture, workflow and lessons there apply here too. This file only lists what differs.

## Sources

Dec 2026: DevKit traces of all benchmark scenes, character select and character creation
(3440x1440, DLSS via OptiScaler), and a full shader dump (fxc disassembly of every shader, 3Dmigoto
HLSL where it decompiled).

## Shader map (game -> benchmark)

| Pass | Game (7.x) | Benchmark | Notes |
|---|---|---|---|
| Tone map | 0x85E777EF | same | |
| Saturate copy | 0xF8F57F0A | same | |
| LUT + filters | 0x1F264D17 | 0x27EBC404 | no `lerp(input, graded, cLutParam.z)` (added in 7.2); not drawn on the character screens |
| Vignette, composite | 0xCDC56365, 0x712EB335 | same | |
| Scene copy to back buffer | 0x6CFFD968 / 0xB0CE42B9 | same | |
| Fullscreen gamma | 0xF6E81A1B | same | in the dump, not in the traces |
| Bloom bright pass | 0xD31DE90F | 0x830999CB | no sqrt encode of the input; the rest of the bloom chain is the same bytecode |
| Bloom blur / merge / VS | 0xBF06786C, 0x5E42F039, 0x1E38C801, 0xFE5B6B3E, 0x9B242D09 | same | composite into the scene is 0xB0CE42B9 (game: 0x749A1AA3) |
| AO prefilter | ? | 0x19574DF1 | |
| AO main | 0xB88AE7DF | 0x4EDFD7F0 | see below |
| AO denoise | 0x7E61645C, 0xD80B1E5E | same | |
| AO temporal | 0x595895C7 | 0xCF2A89B1 | same bindings and output layout `(ao, ao, weight, 0)` |
| View depth after the AO | 0x18A005E9 | 0x52343BF2 | t0 full res depth, t1 full res G-buffer normals, draws at half res |
| Letterbox sprite | 0xF902BB07 | same | the benchmark overlay draws more 12 index sprites into the back buffer: the bars are the one with first index 0 and vertex offset 0 |

## AO differences

- Constants: `cConstant0[6]` at **b0** in every AO pass (the game's main pass has the camera at b0
  and cConstant0 at b1). No camera constant buffer is bound in the AO passes at all, so nothing
  can transform between view and world space there.
- G-buffer normals (`g_SamplerGBuffer`, the main pass's t2 is a half res copy by 0x7B844194) are
  **view space**: `n * 2 - 1`, z towards the camera; the main pass uses `(n.x, n.y, -n.z)` in its
  +z forward view space. That is also CORTAO's view space directly.
- Thin occluder material ids: bits 5-6 of the G-buffer w; every id but 0 gets `cConstant0[5].x`
  (game: 3 bits, id 1 -> [5].x, id 7 -> [5].y, not applied when the center pixel has them). The
  half res pass reads them at `int2((pixel + offset) * 2 + 0.5)` (full res coordinates).
- Rest identical in the dump: radius blend, slices, final power, `max(0.03)`, `/ 1.5`.

## Startup devices

With OptiScaler the benchmark creates its D3D11 device first and then about 20 more D3D11 and
D3D12 devices that are destroyed again right away, all before the first frame (ReShade.log). The
FFXIV mod's `ao_full` / `bloom` created their pipelines on every D3D11 `init_device` and reset
everything on every `destroy_device`, so after startup they had none: the full res AO and the bloom
pyramid silently didn't run (AO sliders and modes did nothing). Both now keep the first D3D11
device and ignore the others (`State::device`).

## Not ported

- **Sky occlusion**: the sun cascades look like the game's (2048x2048 viewports stacked at y 0,
  2048, ... 8192 in one depth target, so the detection may work), but the sky passes run behind the
  AO main pass and need the main camera there (`sky_occlusion_build` reads the camera CB at b0,
  CORTAO turns its rays into world space with `m_ViewMatrix`), and the benchmark binds no camera in
  the AO passes. The normals are view space too (the GT-VBAO sky pass expects world normals). A port
  would capture the main camera CB from a scene draw and convert the normals; not tried.
- **Lighting (BRDF, contact shadows)**: the 7.0 light pre-pass is a different design: the sun
  (0xD8CDA48A, drawn five times with stencil masks, once per cascade) samples the shadow map
  itself (no shadow mask), G-buffers `GBuffer/GBuffer1/GBuffer4`
  at t4-t6 (no GBuffer2), `g_ShaderTypeParameter` is a cbuffer, the light shaders (e.g. 0xF435C9A6)
  have their own local shadow maps in between. The FFXIV generator (`scripts/`) assumes the 7.x
  layout; a port means a new generator and hand ports of the sun variants.

## Open

- Untested in the benchmark: everything (built from traces and the dump only).
- Character select / creation: same AO and post passes as the scenes (traces), no LUT pass.
