# FFXIV mod: handover notes

Technical state of the `ffxiv-modernize` branch (fork `ELITExTB/renodx`) for whoever picks the work
up next, human or AI. Read this, `CHANGELOG.md` and the repo's `AGENTS.md` files first.

State: release 1.11.0 (tag `ffxiv-v1.11.0`, created by hand).

## Folders

Sorted by topic (Dec 29, 2026). The rest of this file names files without their folder; every file
name exists only once. Commit hashes and notes from before may still show the old flat paths.

- Main folder: `addon.cpp`, `shared.h`, `common.hlsli`, `user_settings.hpp`, `metadata.json`, the docs.
- `ao/`: ambient occlusion, sky occlusion, `ao_masks/` (generated), `cortao/`.
- `lighting/`: sun and local lights, `point_lights/` (generated), diffuse BRDF, contact shadows,
  background composite, GI, SSR, water reflections.
- `postprocess/`: bloom, fog, light shafts, vignette, depth of field, motion blur, sharpening, scene finish.
- `tonemap/`: tone map, LUT, gamma and eye adaptation passes, Prism (`prism.hlsl`, `prism_custom.hpp`).
- `materials/`: material pack, parallax pack, rain puddles, reactive pupils, `irises/`, `rain/` and `snow/` (generated).
- `ui/`: menu, presets, info and performance pages, update check, debug views.
- `core/`: state backups, scene copies, positions, shader injection, shader pack loader and ABI, final
  and swap chain proxy shaders, ReShade before UI.
- `scripts/`: generators, pack builders, dump tools.

New files go into the topic folder. Shaders are embedded by file name (`__ao_full_main`), found in any
folder: don't use a name twice. Hand ported `*_0x*.ps_5_0.hlsl` belong directly into a topic folder,
generated ones into a subfolder of it: that is how the scripts tell them apart. `release_version.h`
(written by the release workflow) stays in the main folder. No `.cso` files in here: CMake would embed
them, so the pack builders cache theirs in `build/ffxiv-pack-cache/` (safe to delete). A checkout from before Dec 29 may still have
`.material_pack_cache/` and `.point_light_pack_cache/` here: delete them.

## Workflow

- **Build:** Windows with fxc (Shader Model 5.0). fxc is stricter than other compilers: declare
  before use (cbuffers before an include that reads them), no SM6 features. Build only the ffxiv
  addon target.
- **Shader check without Windows:** slang can catch most HLSL errors, but it isn't fxc. A shader
  that passes slang can still fail in fxc; the user's build log is the reference.
- **Testing:** in game with the RenoDX DevKit. Its **Trace** writes every draw/dispatch of a
  frame (shader hashes, bound resources, render targets) to `reshade.log`. Best tool for render
  order questions. Trace options: "Trace Descriptor Tables" on, the rest off is usually enough.
  The trace shows the game's calls only, not the mod's own compute passes or pushes.
- **Commits:** `[mod:ffxiv] Summary` titles; the CHANGELOG gets an entry under `## Unreleased`.
  (Add a `## Unreleased` heading above the last release first if there is none; the heading must
  be on its own line, the release workflow matches `^## <version>`.)
- **Releases:** rename `## Unreleased` to the version, push; the release (tag `ffxiv-vX.Y.Z`,
  target `ffxiv-modernize`) is created on GitHub by hand with that section as notes, or the tag is pushed
  (worked from the agent session for 1.18.0, only after Tom's yes). The new tag starts `.github/workflows/release-ffxiv.yml`, which
  writes `release_version.h` from the tag (the version the Info page shows and the update check
  compares), builds the addon and attaches `renodx-ffxiv.addon64` / `.pdb` to the release (and rewrites the
  notes from the CHANGELOG section plus a link to the README at that tag), no manual build needed. The
  workflow neither builds nor attaches the three shader packs (`renodx\*.pak`; they need the shader dump):
  build them locally and attach them to the release by hand.
  The section starts with a line `**Shader packs:**` above `### Added`: each pack's version (as on the Info page, from
  `core/shader_pack_abi.hpp`) and since which release it is unchanged, so that people see whether they have to
  download it. Compare the SHA-256 of `build/Release/renodx/*.pak` with the last release's files (`digest` in the GitHub
  API): a changed file needs a higher `pack_version`. `renodx-ffxiv.zip`, also by hand: the addon from the new
  release (the local one says "dev build"), the packs and the current `README.md` (1.17.0 and 1.18.0 had 1.16.0's).
  If the branch already has newer
  commits, the tag must point at the release commit: the release form's target list only shows
  the default branch, so push a helper branch at that commit and pick it (deleted afterwards by hand on GitHub:
  deleting remote branches from the agent session is blocked like tag pushes).
  If no "Release FFXIV" run starts within a few minutes of publishing (happened once, 1.10.0: no
  run, no asset), the tag event was lost: delete the release and the tag on GitHub and create the
  release again; a manual "Run workflow" only makes a test build without a release asset.
- **Licenses:** everything must stay MIT compatible. Ideas from other projects are reimplemented
  and credited (credits in `addon.cpp`). No code from GPL/AGPL (Skyrim Community Shaders,
  Gaolbreak) or non-commercial (ReBlur) projects; reading their docs for concepts is fine.
  Repos without a license file (e.g. BetterShadows) are all rights reserved: facts only.

## Debugging lessons

- **"Debug: Lights Off"** (Diffuse BRDF) zeroes the diffuse output of every light the mod
  replaces. Anything still lit is a light shader the mod doesn't cover. Trust that signal.
- FFXIV draws the same lamp with different shader variants depending on whether the camera is
  inside the light volume. Effects that only one variant has (contact shadows, BRDF) pop in or out
  when the camera crosses the volume.
- When matching trace hashes against the mod, search recursively: the light wrappers live in
  `lighting/point_lights/` (1573 files), not in the game folder itself.
- Captured resource views (G-buffers, motion blur inputs) must be captured every frame and dropped
  at present. FFXIV pools textures; a stale view shows whatever the game reuses it for.
- The character window preview draws a second, smaller scene (576x960) with some of the same
  shaders, earlier in the frame and without the AO chain.
- FFXIV caches its bound D3D11 state and skips binds it thinks are still active (the vignette mask
  after the scene copy sets no blend state). The `RenderPass` state revert was not enough for the
  scene passes behind the upscaler: haze, glow and ground looked different (darker) whenever they
  ran, even with film grain at 1. `D3D11StateBackup` in `addon.cpp` saves and restores the state
  directly on the device context around them. Symptom to recognize: the image changes in places
  the pass doesn't touch, in a blotchy pattern, not as a function of brightness. The other passes
  (AO, sky occlusion, bloom) still rely on the `RenderPass` revert and show nothing like it so far.

- glslangValidator segfaults on matrix component swizzles (`m_ViewMatrix._m00_m01_m02`). For a
  syntax check of the AO main shaders, replace them with `m_ViewMatrix[0].xyz` etc. in a copy.

## Architecture

### Performance page (`performance.hpp`)
- D3D11 timestamp queries on the game's immediate context (other devices' presents are ignored),
  one disjoint query per frame (present to present), read back with
  `D3D11_ASYNC_GETDATA_DONOTFLUSH` once ready, oldest first by sequence number, never waiting; a
  slot still pending when its turn comes skips a frame (counted). Disjoint frames (GPU clock
  changed) are used and counted: dropping them left the page empty for good (Tom, Dec 17: it showed
  numbers once, then never again). An empty 0.5 s window keeps the last numbers.
- `performance::Scope(cmd_list, id, active)` (RAII) around the mod's passes in `addon.cpp` (GPU +
  CPU time), active = the feature runs, else no queries and the row shows "off".
  `performance::TimeDraws` wraps `on_draw` / `on_drawn` of a few fullscreen game draws (an
  `on_drawn` makes mods::shader replay the draw). `performance::TimeSpans` (on_draw only, no
  replay) for the ~1400 point light shaders: the first draw opens a span, the next measured point
  (scope, draw, span of another row, present) closes it; one span instead of 2 queries per draw.
  Game passes: AO Pass and Bloom Bright Pass / Merge are the game's draws (also vanilla), not mod
  passes.
- CPU time per frame travels with its frame (Frame::cpu_ms) and is added when the frame is read
  back; recordings take only frames started during them (recording_id).
- No queries unless the page was drawn within the last second or a recording runs. Recording:
  `renodx-ffxiv-performance-<date>.csv` next to the add-on, one line per measured frame (seconds,
  GPU frame ms, disjoint 0/1, one column per row in `ROWS` order). Stop button with a fixed ImGui id
  (`###StopRecording`): its label counts frames, a changing id swallowed the click.
- Melchior's review 8 (performance part) checked and fixed by Claude, Dec 17; tested in a
  simulation with a model GPU (latency, all-disjoint, far behind, recording). Not done: `Id` as
  `enum class` (index use everywhere).
- Melchior's review 9 (checked by Claude): confirmed the disjoint diagnosis (no other path in the
  old code). Fixed: Sun Light tooltip (it's TimeDraws, not a span); deferred contexts don't touch
  span / pending_draw; Scope predicates match the early returns (Scene Finish: back buffer target;
  Fog: hue preservation > 0; SSR: only the first of the two composites; AO temporal: spatial_ready);
  an interval longer than its frame is dropped (counter jump in a disjoint frame); skipped frames
  shown in the bottom line; reopening the page starts fresh (no numbers from before the pause).
  Left: a persistent overlay device presenting before the game, or two swapchains on the game's
  device (not seen).
- Dec 18 (Tom, release 1.15.0): in the game the page sometimes never started (0 frames recorded)
  until a ReShade screenshot (it syncs the GPU). Cause (his diagnostic line: 46 started, 46
  unusable per 0.5 s): the driver reports the disjoint query done before the frame's timestamps;
  Resolve took the frame as done, read the timestamps with DONOTFLUSH (S_FALSE) and threw it away,
  every frame. Fix: a frame stays pending until frame_end, disjoint, frame_begin and every interval
  timestamp return S_OK. The simulation models it (disjoint done at once): 21 started / 21 unusable
  before, measures after.
  First guess (kept as insurance): queries never sent holding up the in-order readback. A frame
  older than FRAME_LATENCY presents gets one context Flush (Frame::flushed; all GetData calls use
  DONOTFLUSH and stop at the first S_FALSE, review 10 #1/#2: flags 0 on every query flushed up to
  3 times per present), one older than DROP_AFTER_PRESENTS (60) is given up (counted).
  Review 10 also: presents of other windows go to an atomic counter (#4, they may come from other
  threads; read directly while no present of the page's window came, else it always showed 0, #3);
  Reset() keeps the last recording's results and shows "Recording stopped" after a device change
  during a recording (#5).
  Also: only presents of the page's window count (page_hwnd from the effect runtime, compared with
  swapchain->get_hwnd(); Dalamud windows outside the game have their own swapchains on the game's
  device and stepped the frame ring); a changed device of that window resets. "Measuring..." shows
  skipped / given up / other window presents per 0.5 s for reports.
- Adding a row: an `Id` before `ID_COUNT` (mod passes before `FIRST_GAME_PASS`), its `ROWS` entry,
  then a `Scope`, `TimeDraws` or `TimeSpans` where the work happens.

### Settings and injection
- `addon.cpp`: shader table, settings (Simple/Advanced via `SettingsMode`, global), presets,
  callbacks. `shared.h`: `ShaderInjectData` (68 floats) and the `CUSTOM_*` macros.
- Defaults (Jan 2, 2027, Tom's decision): only the tone mapper (PsychoV) is on, every other effect off or vanilla. Give
  new effects a default of off; the sliders behind a switch keep useful defaults. Loading decides per key: saved
  ones keep their value, keys missing in an older preset, unused presets and Reset All get the new defaults.
- Author's Choice (`ApplyAuthorsChoice`): Tom's preset 1 of that day as a fixed list, but with CORTAO (he had GT-VBAO on
  there). Only the modes it uses, with middle qualities for CORTAO, SSR and GI (they depend on the GPU);
  brightness, letterbox, ReShade Before UI and global settings are left out. A new setting has to be added to
  `OnPresetOff` and, with Tom's value, to this list.

### Tone mapping and grading
- `Tonemap_0x85E777EF`: HDR tone mapping (Vanilla / None / PsychoV / RenoDRT / Prism), color grading, film grain,
  motion blur (`motion_blur.hlsli`, velocity + depth captured at the AO temporal pass), Hue Shift
  (blends the HDR color towards the clipped vanilla hue and saturation in OKLab, lightness stays
  HDR, fades out on near white; hue alone with HDR chroma turned bright blonde hair lime).
  RenoDRT is type 3, the same value as `renodx::draw::TONE_MAP_TYPE_RENO_DRT`, so `ApplyRenoDRT`
  (`common.hlsli`) just calls `renodx::draw::ToneMapPass(hdr)`; BuildConfig reads its options from
  the `RENODX_*` macros in `shared.h`. Same neutral 18% anchor as PsychoV, same SDR LUT bridge
  afterwards. RenoDRT's own hue shift stays off (`RENODX_TONE_MAP_HUE_SHIFT 0`): our Hue Shift does
  the vanilla clip look for every tone mapper. Curves offered: Reinhard and Neutwo (upstream's
  skill advises against Daniele and Hermite for new work).
- `PostTonemapPreLUT_0xF8F57F0A` (saturate copy), `LUT_0x1F264D17` (LUT + filters, AO debug view),
  `Vignette_0xCDC56365`, `FullscreenGammaCorrection_0xF6E81A1B`, final/swap chain proxy shaders.

### Ambient occlusion (`ao_full.hpp` + `ao_*` compute shaders, `ao/cortao/`)
- Replaces the game's half res XeGTAO (`AO_0xB88AE7DF`) with GT-VBAO or CORTAO, half or full res,
  or runs the game's XeGTAO itself at full res (Vanilla Full, see below).
- Full res: depth + normals captured at `0x18A005E9`, but only the draw right after the AO
  temporal pass `0x595895C7` (`capture_armed`; the character preview draws `0x18A005E9` too).
  The game's AO SRVs are redirected to the mod's result.
- CORTAO is Daniel Isheden's (MIT, `ao/cortao/LICENSE`).

### Sky occlusion (`sky_occlusion.hpp`, `sky_occlusion*.hlsl`)
- Sun shadows (trace, outdoors, max settings): one depth atlas 2048x10240, 5 cascades of 2048x2048
  stacked vertically (viewport y 0, 2048, ... 8192), 97/211/245/396/533 draws. Casters project with
  `g_CameraParameter.m_MainViewToProjectionMatrix` (944 byte CB, b0 or b1 depending on the VS); a new
  camera CB per cascade is all that changes. Every camera CB holds the main camera's view matrices
  (`m_InverseViewMatrix` = main view -> world, the wind casters use it). World is y up. Right after
  the cascades: cloud shadow map (3x 256x256, `0xFDA965B0`).
- Detection: depth target taller than wide (vertical strip) + square viewport of its width; the
  cascade index is viewport y / width. At the first draw of each cascade its camera CB is copied
  (944 bytes) into the mod's buffer, nothing else happens during the shadow pass.
- Behind the AO main pass (main camera at b0, AO constants at b1), when the cascades are complete:
  `sky_occlusion_build` (main view and each cascade's clip -> camera relative sky space; cascade
  inverse: its affine `m_MainViewToProjectionMatrix`; placement of two 2048x2048 r32_uint height
  maps, near +-128 m, far = range + 8 m, texel snapped; height +-max(100 m, far extent)),
  `sky_occlusion_scatter` (every atlas texel is the first surface the sun hits, reprojected with
  InterlockedMax into both maps; skips cleared depth and the near plane where pancaked casters
  sit; the fine near cascades are read in blocks about one near map texel wide, one write per
  block), `sky_occlusion_downsample` (6 max mips per map), `sky_occlusion` (half res, per pixel
  horizon search, 8 directions x 6 steps from 1 m to the range, cos weighted 1 - sin^2; a step
  reads the near map while inside it, else the far map, at the mip whose texel is about an eighth
  of its distance). Multiplied into the AO in the full res temporal pass (t23, half res, skipped
  when unbound).
- Button "Log Shadow Cascades" (Advanced): the sky data is copied to a staging buffer at the next
  sky pass and read 3 frames later: the log lists each cascade's width and the distance of its near plane center from the camera, which
  shows the game's shadow distance (the useful limit of the range).
- History: the first version replayed every cascade draw into the height map (natively, own
  targets and states). It worked, but cost 30-40 fps on a 7900 XTX (1500 extra DX11 draws plus
  state save/restore); the cascades contain different objects each (only ~40 % of cascade 1's
  draws are also in cascade 5), so replaying one cascade wasn't an option. The scatter version
  with one full res map cost 6-12 fps; then came the block scatter, half res and the two maps.
- Camera CB slot: read from each VS's DXBC reflection (RDEF, binding `g_CameraParameter`) at
  `init_pipeline`, keyed by the native `ID3D11VertexShader*`. Matching the buffer by its 944 byte
  struct size failed in game (the D3D11 buffer is larger). The first match is logged with slot and
  real size.
- Verified in game with the replay version (open world, dungeons, all times of day): camera CB at
  b0, 1024 bytes; the result looked right, so y up and the view signs hold. The scatter version
  (copy from the game's dynamic CB, cascade inverse) looks the same in game. No effect where the game draws no casters into the
  cascades (caves, dense forests without open sky; the atlas is still bound, only the cloud shadow
  draw happens). Current version (block scatter, half res, two maps) verified in game: looks
  right, costs about 10 fps at 1024 m range (128 -> 118 fps, 3440x1440, 7900 XTX).
- Cascade log (max shadow settings), width / near plane center distance per cascade: one zone
  41/11, 86/30, 160/59, 307/114, 578/222 m (shadows reach about 500 m), another zone
  96/29, 289/98, 910/309, 2152/761, 4563/1658 m (several km). The shadow distance is set per
  zone; the range max stays at 1024 m (beyond that a hill sits a few degrees above the horizon
  and barely occludes, and the far map texel would grow past 1 m). The cascades are fitted to
  the view frustum, so they cover little behind the camera.
- Works with the Dalamud plugin BetterShadows at a higher shadow resolution than the game menu
  allows (tested in game). Nothing assumes 2048: detection, scatter and blocks follow the atlas
  size. Doubled shadow resolution made no visible fps difference (the horizon search
  dominates, not the scatter). Changed cascade splits are untested,
  but everything is read from the cascade cameras.
- AO Debug View: drawn in the tone map pass (t10) and again in the grading pass when that runs;
  the game skips grading in some zones, the debug view used to be missing there.

### Bloom
- Game chain (3440x1440): adaptation `0x7F65DAF2` -> bright pass `0xD31DE90F` (half res in,
  quarter res out, sqrt encoded) -> blur `0xBF06786C` / `0xB0CE42B9` / `0x5E42F039` x2 ->
  merge `0x1E38C801` -> `0x5A8C9B6B` -> composite `0x749A1AA3` -> tone map.
- Bright pass: threshold lift + soft knee (0 / 0 = vanilla). A knee can make single bright
  points drop out of the bloom; that is expected.
- **Pyramid** (`bloom.hpp`, `bloom_*.hlsl`): compute passes behind the bright pass (`on_drawn`),
  6 levels, 13 tap down, tent up, blended by scatter 0.4-0.7 (Bloom Radius 0-200 %). Works in the
  game's sqrt encoded space on purpose. The merge samples it at PS t20 with a 9.18x gain: the
  game's `0x5E42F039` weights sum to 3.03 and it runs twice. The result is unbound after the merge.

### Lighting
- `diffuse_brdf.hlsli`: Lambert / EON / Proxima (Callisto) / Hammon / Debug. Hammon's rough term
  is capped at 2x (`1 + 0.5 / max(N.H, 0.5)`); back facing normals fade to vanilla.
- `screen_space_shadows.hlsli`: contact shadows (own implementation). Sun: squared like the game's
  shadow. Point lights: optional, with a Debug mask mode (white = lit).
- **Sun shaders**, hand ported (all bind G-buffer 1/2 at t4/t5): `SunLightMain_0x9DC59665` (3 fake
  specular lights), `0xEEB01C17` (2), `SunLightFakeSpecular_0xEFF706B6` (1), `SunLight_0xABA675C4`
  (semi transparent), underwater `0x5FA9D33C`, `0x0E4B9506`, `0x71EEC21F`, `0x6A2EEAD2`.
  The fake specular lights share `sun_fake_specular.hlsli` (`SUN_FAKE_SPECULAR_COUNT`).
- **Generated wrappers & external shader packs** (`shader_pack.hpp`, `scripts/shader_pack.py`,
  `lighting/point_lights/Sun_*.hlsl`, `point_lights.hpp`, `scripts/generate_point_lights.py`,
  `scripts/build_point_light_pack.py`):
  - Local point/spot/area lights (1,572 variants): disassembled in memory from CRC32-verified
    `.cso` binaries, wrapped via `generate_point_lights.Generate()`, and packed into
    `renodx\ffxiv-point-lights.pak` (~8.9 MB LZMS, loaded by `light_prepass.hpp` via
    `shader_pack.hpp`). Replaced only when BRDF != Lambert, Point Light Specular < 100%, point
    light contact shadows, or sky occlusion are active (`OnPointLightReplace`). Entries whose
    original samples the AO carry `kFlagSamplesAo`; only those are replaced just for sky occlusion,
    which stays paused while the pack isn't loaded. The builder finds them in the original
    disassembly and compares them with `scripts/point_light_ao_hashes.txt` (924); if they differ it
    writes nothing. After a game patch: check the printed changes, then build with
    `--update-ao-list`; the add-on doesn't need a rebuild for that (but see the ABI rule below: an
    older pack lacks the new lights, which sky occlusion then darkens). It also stops if a light samples
    the AO but isn't recognized as a light, or if an AO read wasn't rewritten to `.y`.
    Material G-buffers are captured at the sun draw and pushed to t20/t21.
  - **Pack versions** (`shader_pack_abi.hpp`, RXMP v4 header, shown as `v<ABI>.<pack version>`): every pack has
    its own number pair (`MATERIALS_PACK`, `POINT_LIGHTS_PACK`, `PARALLAX_PACK`), so a change to one doesn't
    make the others outdated. Pack shaders are compiled against the byte offsets of `ShaderInjectData`, so a
    pack from before a layout change would read wrong settings. The add-on only loads a pack with the ABI it
    expects of it; the same ABI with another pack version loads (an older one is noted on the Info page). Below
    each pack the header lists the fields its shaders read as `static_assert`s (4, 11 and 7, no pack reads
    another's): the add-on doesn't compile when one moved, and the builders refuse to run when the list
    differs from the sources (`PACKS` in `shader_pack.py` has the includes and scripts of each). That list is
    found by text search, so the builders also check every compiled shader (`CheckInjectionReads`: the `cb13`
    reads in the bytecode, cached ones too) and name the shader and byte when one reads a field that isn't
    listed for its pack. New sliders: add their fields after `custom_parallax_sun_z` (or use a pad), then
    nothing needs a rebuild. New fields that only a new pack reads can be added to its list by hand with the
    same ABI: the older packs don't read them. Otherwise `python scripts/shader_pack.py --new-abi <pack>...`
    (`--check` names the packs), rebuild those packs and the add-on. Raise a pack's ABI by hand too when its
    texture slots (t20/t21, t24, t25), their contents or the meaning of a field change (no check sees that),
    and the point lights' for a release after a game patch that added AO-reading lights (the add-on can't tell
    that an older pack is incomplete). Raise its `pack_version` when a published pack gets new or changed shaders.
  - `lighting/point_lights/Sun_*.hlsl` (8 wrapped + 6 capture-only entries in `point_lights::kSuns`):
    shadowless sun variants kept embedded (~0.2 MB) so sun lighting and G-buffer capture always
    work even without packs.
- Coverage check (Nov 2026 dump, 1710 pixel shaders with `g_LightParam`): every light shader is
  replaced. The 116 others aren't lights: 104 local light shadow masks (`g_OmniShadowParam`, write
  o0.x only), 8 sun shadow masks (`g_DirectionalShadowParameter`, `g_SamplerShadow`, o0.x only), 4
  occlusion volume masks (box/plane clip, `g_SamplerOcclusion` or constant 1). Forward lit shaders
  (`g_PS_ModelLightParameters`: ambient + 1 directional + 4 point lights in a CB, 264 shaders) light
  in the material pass without G-buffers; not covered, a different approach.
- **asm translation** (`scripts/asm_to_hlsl.py`): 3Dmigoto fails on about half of the light
  shaders. This script turns the DevKit's fxc disassembly into HLSL with 3Dmigoto style names
  (raw float4 registers, asint/asuint for integer ops, cbuffer structs from the reflection header).
  Literals carry 6 decimals (disassembly text). Validated in game: Lambert + contact strength 0
  must look identical with point light contact shadows on and off.

- **AO masks** (`ao/ao_masks/`, Dec 2026): 59 light pre-pass masks read the AO too (57 lamp shadow masks
  with `g_OmniShadowParam`, 2 occlusion volume masks; one output o0.x): mask = min(lerp(1, AO.x, k),
  shadow). With the sky occlusion, x holds the sky term, so lamps with shadows got darker under
  cover, and near the distance where the game switches a lamp from the unshadowed light to the
  shadowed one (mask + 0xAB9227D4 etc.) the brightness jumped back and forth: flicker on the ground
  (Tom, Ul'dah at night, Dec 2026). Replaced while the sky occlusion is on, reading y like the
  generated lights. 0x42CB8C43 (writes 0 with no color writes) is the stencil marker before the
  lamps' masks and lights; skipping it in the DevKit turns those lights off.

### Parallax mapping (`parallax.hpp`, `parallax*.hlsli`, Dec 2026)
- **The game's POM**: 1,632 background materials (352 with one texture layer, 1,280 with two), all with
  the same block per layer: height in NormalMap .z, depth `g_MaterialParameter[14].w` / `[15].w`,
  `(8 + 42 * (1 - N.V)^2) / (mip + 1)` steps (fewer for flat reliefs and weak layers), one secant step,
  only below mip 3.5 with an unclamped smoothstep fade from mip 0.5, and a cavity term from 4 texels.
- `scripts/build_parallax_pack.py` translates them, puts `TraceParallax` in place of every block and
  `EncodeParallax` around `o3.z`; it stops when a shader doesn't have exactly the known form.
  Candidates are found by the constant 42 or by a loop with `sample_d`, so a changed march is reported.
  After changes to the patcher run `scripts/test_parallax_patcher.py <cso folder>` (2 s): it breaks some
  shaders in the ways a game patch could, every one has to be refused.
  Improved Parallax off = the game's march; both switches off = the game's shaders.
- **Self shadows**: the material marches from the hit towards the sun and stores 15 shadow levels in
  G-buffer 3 .z (RGBA16F), next to the sky visibility the game keeps there (error up to 0.004) and the
  relief's height. All half floats from 2 up are in use (16 x 15 x 128 values), the channel is full.
  Pixels with neither shadow nor height keep the game's value. Parallax packs with ABI 1 wrote it differently, and
  add-ons with ABI 1 can't read this one, hence ABI 2. Only two shaders read .z, both decode it: the composite (replaced while the
  shadows are on) and `SkyVisibility_0xADE72072`. A new reader after a game patch would see values
  outside 0..1: check the G-buffer 3 readers in the new dump. The albedo's alpha isn't free (dither
  resolve `0x1BD53681` and TSCMAA `0x7CF8E3A9` read it).
- `0x1BD53681` (t1) and `0xECCEFA8D` (t4) also read .z of a `g_SamplerGBuffer3`, but get another
  texture: compared by resource in both traces (title screen, character editor, Solution Nine). The
  decals that draw into G-buffer 3 there write 0 to .z, with the blend state of the solid materials.
- Changes wait for the composite: a present between the materials and the composite (another window)
  keeps everything. At the 8th one without a composite the scene is given up and the shadows stop.
  If the composite's probes are missing, the mod's one still draws that frame (`CompositeReady`), too dark,
  then the shadows and heights stop; ReShade.log gets one warning. Never seen. The game's one would take
  the packed values for a sky visibility of up to 65504.
- The sun shaders read it at t25 (view kept from `0xADE72072`, which draws right before them). The sun
  direction the materials need is read back from the sun's constants, 3 frames old, in world space.
  No sun for 8 presents (interiors, loading): no shadows.
- **Checked** (Dec 30, 2026): every shader of the pack rendered against the game's with synthetic
  textures at five angles and distances: with both switches off at most 0.1 % of the values differ by
  more than 0.002. In game by Tom: several zones, times and weathers, about 1 FPS.
  After the review fixes also switching the shadows off and on and changing zones. Not tested: Dalamud
  windows outside the game window (multi-monitor option, Tom doesn't use it) and a device change.

### Rain puddles (`puddles.hpp`, `puddles_*`, Dec 2026)
- **Where**: a pass over the finished G-buffer behind the velocity pass 0x4C699FFE, the first one after
  it, so AO, lights and reflections all see the puddles and none of the 5232 background materials is
  touched. The G-buffer views come from last frame's background composite (PS t5, t6, t7, t9).
  `ComputeBackup` spans the draw too: binding the G-buffer as render targets takes it off the game's CS
  slots.
- **Wetness**: the game has one value for the world; every background material writes it to G-buffer 1 .w,
  times "faces up" and a sky visibility baked into the mesh. Open ground in the rain > 0.8.
  G-buffer 0 .w is the shader type / 255: background >= 128, 224 = grass (0x1E9355EB), below = characters.
- **Puddle**: noise fixed in the world as the ground's height, water level from wetness, Amount, slope
  and cover. Drawn as normal up, roughness 0.04, half the albedo, no wetness left. G-buffer 4 only where
  it holds a normal (as `SsrLoadSurface`).
- **World maps** (512x512, a cell always at the same texel, tile bits tell which one it is). Everything
  taken around the pixel on screen moved with the view, so all of these are maps:
  - cover (0.5 m): roofs from the sky occlusion's near map, mip 2. That map is fitted to the view each
    frame, so heights rise at 2 m/s and sink at 0.25 m/s. Its center now snaps to mip 2 texels, else a
    cell held other casters after every 12.5 cm.
  - ground (0.4 m) + flatness: `puddles_ground` finds cells (atomic minimum into a map of candidates, so
    the result doesn't depend on the order of the threads), `puddles_measure` takes them in and measures
    each known one at its center (reprojected, averaged, characters left out by shader type),
    `puddles_flatness` fits a plane to 5x5 cells. The flatness moves at 0.5 per second, so puddles fade
    instead of jumping. A cell holds one floor: the mask skips cells more than 1 m above or below the
    pixel, and takes the slope from the depth there (ground below a bridge).
  - water (1 m): the puddle pass runs long before the water, the G-buffer holds the ground below it, and
    puddles there shone through. The game draws water into a second G-buffer with a copy of the depth,
    then copies that depth with 0xC47369C6 before hair and glass follow. `puddles_water` runs there
    and keeps the water's height for the next frame. Ground below it gets no puddle. It fades out with the
    share of known cells: on the beach in Mist the puddles ended in steps of 1 m. It needs copies of
    the velocity pass' constants: the game writes b1 again in between in 6 of 11 traced frames. Each cell
    is averaged once per frame (the count bits hold a frame stamp, frame % 15: a cell last seen exactly 15
    frames ago waits one frame more). Which of its pixels counts depends on the order of the threads.
  All maps are made anew after 8 presents without the scene (loading screen). Not cleared: in the test
  program on an RX 7900 XTX the ground map kept its content when cleared to the same value again (WARP
  clears it; not reproduced with simpler shaders, cause unknown).
- **Time**: `custom_puddle_frame` and `custom_puddle_seconds` count puddle passes. `custom_frame_index` and
  `custom_frame_time_ms` also count the presents of other windows.
- **Tried and dropped**: slope per pixel (straight triangle edges cut the puddles); slope from a ring of
  samples on screen (the character's outline, restless on uneven ground); a ground map with its latest
  value (jumps); guessing hidden cells from their neighbors (depends on the order they were found in).
- **Numbers** (test program with the built shaders, uneven ground, pixels changing > 0.1 per frame):
  turning the camera 0.19 % with the ring, 0.01 % now; walking 0.14 % and 0.002 %. Puddle pixels below
  water ~103,000 before, ~10 now (up to ~130 while turning, ~8,000 for one frame after a hard cut).
  At 3440x1440: mask 0.24 to 0.32, ground + measure + flatness 0.06, water 0.05 ms, without cover pass and
  draw. Level bridge above sloped ground: 14,926 puddle pixels on the slope before the review, 0 now.
- **In game** (Tom, Dec 30, 2026): roof edges, uneven ground in Gridania, the character in front of
  puddles, water; after the review again, with bridges and a zone change in the rain (the puddles fade in
  anew there, the maps start empty). Not tested: HDR10 output, a device change.
- **Rain, splashes and snow under roofs** (`materials/rain/`, `materials/snow/`, generated by
  `generate_from_asm.py`; `rain_cover.hlsli`): the game only tests drops and flakes against its own roof map
  of 256x256 texels, the splashes not at all. All 14 pixel shaders take the drop's place in the world from
  SV_Position and the camera of the velocity pass (`state.scene_constants`, one buffer for b0 and b1 at PS
  b12) and fade their alpha by `Cover()` (`puddles_cover_map.hlsli`, shared with the mask; maps at PS t23
  to t26, slots no shader of the game uses). A drop right below a roof is covered too if the roof is 2 m
  above the ground there (ground map); characters are casters as well, but lower. Ground not in the
  map, or more than 0.5 m above the drop (a bridge's top: one floor per cell): anything a meter above the
  drop is a roof. Vanilla without a cover map (Dry Under Cover off) and rings, and on targets of another size.
- **Splashes on puddles** (`SplashCover`): the game's two splash shaders (rings and spray, no waves) also end
  where the mask has a puddle, while it has rings of its own. Looked up at the ground straight below the
  pixel: the pixel of a spray that stands up shows the ground behind it. Below the picture the edge pixel
  stands in: wrong for 2 to 10 % of those points in the test, "no puddle" for 54 to 91 %.
- The camera's copy and the depth are only valid until the tone map (`OnToneMapDrawn`, behind all weather in
  the traces, once a frame also with the character window open).
- **Rings** (`RainRipples` in `rain_ripples.hlsli`, also on water, see Rain rings there): 6 layers of cells with one drop per 0.8 s each, a pure
  function of place and `custom_puddle_time` (wraps at 64 s, 80 whole periods). Out as the normal's x and z
  (R8G8 snorm), `puddles_apply` tilts the normal by it. They show while the game draws a rain or splash
  shader (`last_rain`, fades over 2 s), not for snow. Faded out where a pixel is larger than half a wave.
- **Numbers of both** (test program): without a cover map the generated shaders draw the same as the game's
  (60 random inputs each; 1 or 2 pixels in a million at the threshold of a discard differ). Mask without
  rings unchanged bit for bit, rings +0.11 ms at Amount 40, +0.18 with everything under water.
- **In game** (Tom, Dec 30, 2026): roofs, rings and the splashes on puddles; again after the review.

### Rain Light: lit drops, splashes and flakes (Jan 2027)
- The game's rain and snow have one color per layer, no light. `Lit by Lamps` (Weather page, 0 = off) adds the
  lamps' light (`LitRain` in `rain_cover.hlsli`, patched into all 14 shaders by `generate_from_asm.py`), also with
  puddles and snow cover off.
- **Lamps** (`rain_light.hpp`): all 1572 lamp shaders have `g_LightParam` at PS b2, in view space. Form (point,
  spot, soft spot, tube, area), falloff (1/d, 1/d^2, 1/d^3) and clip box are only in the shaders' code:
  `lighting/lamp_shapes.hpp`, by `scripts/generate_lamp_shapes.py <asm folder>` (again after a game patch; lamps
  missing in the dump abort it, as in the other generators).
- **Reading them**: the game maps the same 4 buffers again before every lamp. From the velocity pass to the first
  drops, the map event hands it the mod's own memory, the unmap event puts that into the buffer. Buffers are
  learned at the lamps' draws (their first lamp is missing for one frame). Don't go back to GPU copies between the
  lamps: they make the GPU wait (Tom's recordings: frame +0.32 ms with 0.10 ms in the rows; test program: +0.18 to
  0.26 ms at 90 lamps), and their `performance::Scope` closed the span of `Point Lights`, which showed 0. Nor read the
  mapped memory back at the unmap: 0.9 ms on the CPU at 80 lamps, the exchange 0.03 ms (a benchmark that reads right
  behind its own write shows nothing of it, the compiler takes the source).
- **Safety of the exchange** (review, Jan 2027): the lamp buffers have a mutex of their own, and the first unmap behind
  a map puts the data back, on any thread and also behind the scene: no pointer outlives its mapping. All maps of the
  lamp buffers are counted, also outside the capture: one mapped on two contexts at once is left alone for good. Only
  the first time can its data be wrong for a frame, the events don't tell whose unmap it is. In all 18 traces
  (68,000 maps) the game does neither. Other buffers are sorted out by a bit mask (the mutex for all of them: 0.09 ms
  a frame). Release buffers only without the mutex: `destroy_resource` runs at once, in every add-on. An add-on that
  exchanges the same pointer too would conflict, none is known.
- Lamps and scale count only from buffers bound from their start, the scale only from the scene's own composite.
- **Grid** (`rain_light.cs_5_0.hlsl`): 96x40x64 cells over the picture, 0.5 to 100 m, built once before the first
  drops, splashes or flakes, up to 128 lamps. Forward scattering (half Henyey-Greenstein, g 0.6): brightest with the
  lamp behind. At PS t27 with a sampler at s10 (the game's is put back).
- The scene has square roots of colors times `m_Misc2.x`: `sqrt(color^2 + light * scale^2)`. The splashes' shaders
  don't have the scale and come first, so it is copied at the background composite and is already in the grid.
- Not in it: shadows, the projected textures of some spots, the exact fade to the range (the game's is a texture),
  sun and moon.
- **Numbers** (test programs, RX 7900 XTX): grid as the reference within 0.1 %, all 14 shaders without lamps as the
  game's (40 random inputs each; up to 4 pixels in a million at the threshold of a discard differ). Grid 0.04 ms at
  30 lamps, 0.06 at 95. CPU 0.03 ms at 80 lamps.
- **In game** (Tom, Jan 1, 2027): drops, splashes and flakes, again after the review. His recordings at one place with 0
  and with lamps: whole frame 15.46 -> 15.51 ms, +0.05 (with the GPU copies +0.32, at another place); grid 0.02 ms.
- Performance page: `Rain / Snow Light` (the grid) and `Rain / Snow` (the draws).

### Follow Relief: puddles and snow in the joints (Dec 2026)
- `TraceParallax` compares the height map at the hit with its mean over an eighth of the texture (one more
  sample per layer): -1 joint .. 1, 0 where it is flat, unknown or too far. In G-buffer 3 .z, see Self shadows;
  not G-buffer 2 .w, two later passes and the decals use it.
- `puddles_mask` raises the water by it (`RELIEF_DEPTH`, fades in with the first water). Snow doesn't gather in
  the joints since Jan 2027, see Snow cover. `custom_parallax_height` = the slider, 0 while the
  composite or the RGBA16F G-buffer is missing; it doesn't need a sun. At 0 the puddle mask is bit for bit as before.
- `parallax_sun_shadow` drops the relief's shadows under water and deep snow (masks at t26, t27).
- Test program, synthetic paving, wet ground, Amount 40: under water 46 % of the joints and stones before,
  82 % and 33 % at 70.
- **Checked** (Dec 30, 2026): all 1,632 shaders of the pack against the game's again (as under Parallax mapping);
  writing the height changes no other output. In game by Tom with a test pack of 57 shaders.

### Snow cover (`puddles.hpp`, `snow_*`, Dec 2026)
- The game only draws flakes (`materials/snow/`): a trace of the same place clear, foggy, rainy and snowy has
  no other new shader in the snow, and no constant is named after it. So the flakes are the signal
  (`last_snow`): while they are drawn, `state.snow` grows over 90 s, 10 s after the last one it starts to
  melt (they may not be drawn where the sky is out of view). With the puddles on `state.snow` follows the
  weather without the snow cover too: switched on, it lies as high as it has snowed.
- **Falling leaves are not snow** (Jan 2027, Tom: a full cover in Gridania in fair weather, and it stayed): of the
  four shaders with the roof map and a texture, 0xF0646FCC and 0xA0A0D022 (with depth of field) also read the sun's
  shadow map. The game draws leaves with them (21 to 34 draws of 1 or 2) and the weather of a cutscene (9 draws of
  700, 1.16.0 took it for snow: it only went by the number, `MIN_FLAKES`). Snow is 0xD2CCFFD1 in all six traces of it
  (five of snow in several zones, 10 to 45 draws of 100, 150, 500 or 1000; one of a blizzard, 43 draws of 1000, no
  shader of its own), 0x89DE1BE9 with depth of field. So only those two are in `materials/snow/` (`IsSnow` in
  `generate_from_asm.py`); all else that falls stays the game's, also under roofs and lamps. ReShade.log has one line
  when it starts to snow, with the number. First place to look should snow lie where none falls, or none where it
  snows (a zone whose snow takes shadows?). In game by Tom (Jan 1, 2027): the cutscene stays bare, a cover in every
  zone with snow he went to and in the blizzard. The snow "at the chocobo stable" came from leaves too.
  In game by Tom (Jan 1, 2027): bare after the login and 2 minutes later, grows once the weather is snow.
- **Another place starts bare** (Jan 2027, snow and puddles): a loading screen goes on with all of the scene's
  passes, but draws nothing into them. Traces of a login, a house and the aethernet: 1 indexed draw before the
  velocity pass; 625 in the emptiest room, 1,700 and more outside. So fewer than `MIN_SCENE_DRAWS` in
  `LOADING_SCENES` scenes in a row are one (`OnDrawIndexed` counts from the present on; one line in ReShade.log).
  Only the presents of the game's swapchain count (the first to present on its device): one of a Dalamud window between the
  draws and the velocity pass would look like loading. Not reset at the tone map, the UI behind it has 188 draws.
  Loading, growing and melting also go on while both effects are off: else the last zone's snow came back with them.
  The teleport traces only caught the new zone already loaded behind the black screen. Snow grows over 90 s
  from there, the puddles' amount over 60 s (`state.puddles`, also while it is dry: later rain then only
  follows the game's wetness, as before). Their time is clamped: nothing changes while the game doesn't draw (minimized).
  In game by Tom (Jan 1, 2027), also teleports; no cutscene in the snow yet.
- A camera that moves more than 50 m in a frame (`CameraJumped`, `m_InverseViewMatrix` read back 4 frames later
  without waiting) only gets new maps: a teleport without a loading screen or a far cut in a cutscene keeps
  the snow. Before, the snow lay at once where it already snowed, told by the flakes of the first 3 s.
- Shares the puddles' G-buffer views and maps (`Enabled()` = one of the two; `PuddlesEnabled()`,
  `SnowEnabled()`). `snow_mask` (compute) and `snow_apply` (one draw) run behind the puddles and cover them;
  no pass while there is no snow. The snow's roof map is its own, built with Dry Under Cover off too. The textures in
  the scene's size exist only for the effect that is on (mask and ripples 28 MiB, snow mask 19 MiB at
  3440x1440). G-buffer 3 comes from the velocity pass itself (CS t1).
- Where: normal up (the mesh's from G-buffer 4 where it is one, else G-buffer 0's), roofs, water map, not on
  what glows (G-buffer 4 .w > 0, .rgb squared brighter than 0.03; the composite adds that color whatever
  .w is, .w only goes into the output's alpha). Grass (type 224) too; it was
  left out at first, taken for "nothing drawn".
- Growth (Jan 2027, Tom: real snow doesn't start in patches, nor in the joints): `custom_snow_level` is a depth.
  Grains of 2 cm (the puddles' noise, soft edges) everywhere at once, closed from 0.7 (`CLOSED_LEVEL`), 10 %
  deeper or thinner from place to place. Far away a pixel holds many: their mean (`GrainIntegral`), so near and
  far are as white (test program: within 0.02 from 3 m on). 5 cm with harder edges looked like camouflage. Slopes and
  the edges of roofs take a share of the grains away, as before of the patches.
- A closed cover takes on the ground's normal map: a quarter of it at least, more with Follow Relief while it is
  thin (`SnowRelief`, `snow_relief.hlsli`), which also keeps that much of the relief's sun shadows. Snow Amount 80 ends
  closed with the stones showing, 100 hides most of them. About 0.6 ms for the mask at 3440x1440, 0.5 before.
  In game by Tom (Jan 1, 2027).
- What: G-buffer 0 normal, 1 (specular, roughness, metal, wetness), 2 albedo, 4 the normal. With a specular
  color (G-buffer 1 .x = 1) or a faint emissive G-buffer 4 holds that color, which must not mix with a
  normal: whole grains there, larger ones far away,
  blended between two sizes (hard steps of the size: 48 % of the pixels on their border changed when the camera
  moved 1 cm, 3 % now, as elsewhere).
- Roofs: an own map (`snow_roofs`), the cover map's was restless under trees (Tom, Gridania): the height map
  meets a leaf in one frame and a gap in the next, and other casters when the camera turns. It closes gaps of
  up to 2 cells, rises at up to 20 m/s in a cell's first second in view and all but keeps its height then (rises
  at 0.1, sinks at 0.02 m/s), so snow that lies doesn't vanish. Not the plain maximum of that second: something
  passing for 6 frames left 27 % of the snow below it 3 s later, 99 % with the limit (test program). Own tiles
  (`snow_roofs_tile`): with those of the cover map the closed gaps counted as unknown. A cell needs 5 known ones
  of the 3x3 around it: with a low sun single leaves are lit and the ground isn't, and closing the gaps between
  them made a roof (10 % leaves: 5 % snow below, now 73 %). So gaps without any caster close only as holes of up
  to 2x2 cells or 1 cell wide, and new narrow beams and outer corners stay unknown while the ground around isn't
  lit. First place to look should stripes of snow show below wide roofs. While no snow lies it stays open for corrections.
  A roof missed in that second appears over minutes. Tried first: a mean over 30 s (moves with every longer
  change); always the highest (the snow went when a crown was first seen, half of the ground in a second).
- The game's sky visibility (G-buffer 3 .z, decoded, it may hold a parallax shadow) is `m_SkyVisibility`, one
  value per instance: the snow ended in straight lines at the next piece of ground (Tom, chocobo stable in
  Gridania). Only used beyond the roof map or with the sky occlusion off. Cells without a caster yet (in
  the shadow of something higher, low sun) count less and less where less than half around them is known, open below
  a quarter. Dividing by the known ones alone took open ground at 18:00 for covered: only leaves were lit. The maps are kept
  while no height map is built and start anew after a loading screen.
- Debug View "Snow" (`SNOW_DEBUG_VIEW`): `snow_mask` writes what keeps the snow away instead of the cover.
- One piece of ground at the chocobo stable in Gridania counted as below water, with its exact outline. Cause
  not found; snow lies there on Jan 1, 2027 (Tom's screenshot).
- Edges of roofs (`SkyExposure` in `snow_mask`): over 4x4 nodes 1.5 m apart, so single cells don't show, and the
  snow thins out below the roof. Test program, crowns that are dense, sparse and missing for 3 s
  each, 10 % leaves: the worst second changed 3 to 21 % of the ground with the puddles' map, 0
  after the first seconds now.
- Undersides (palm leaves, normals of the upper side) get none: triangle normal from the depth
  and the view (up to 40 m, fades out to 80). At first only above the camera: a straight line
  through the trees at its height.
- Not done: height, footprints.

### Reactive pupils (`pupils.hpp`, `materials/irises/`, Dec 2026)
- The iris shaders remap the iris texture radially: distance from the iris center normalized to 1
  at the edge (`m_IrisParam[eye].xy` and `g_MaterialParameter[12].w`, the iris radius), then raised
  to `m_IrisParam[eye].z` (eye index from COLOR.y). The edge stays, a larger exponent widens the
  pupil (tested 0.6 to 1.6: fine for every race, iris size and slit pupils). Vanilla never changes
  it (emotes, light). `.xy` scales the whole iris instead.
- 56 variants (Dec 2026 dump): every pixel shader reading `m_IrisParam` with a dynamic index and no
  `g_SamplerLightDiffuse` (24 G-buffer with 5 outputs, 32 forward with 1). The 8 composite variants
  after the lighting use the remapped coordinates only for masks, no visible change, not replaced.
  Generated from the disassembly (`generate_from_asm.py` + `asm_to_hlsl.py`), replaced only while
  the feature is on.
- Brightness source: the game's eye adaptation. Luminance chain 0xD3925C06 (64x64, harmonic mean of
  1 / (L + 0.1)) -> 0xC89A4238 (16, 4) -> 0xCC67540A (1x1) -> 0xB5910EBC (1x1, cAdaptLumParam:
  exposure = key / adapted luminance, clamped; ping-pong between two targets; VFX read it as
  g_ToneMapSampler). The tone map itself uses a CPU constant (cCommonTexParam.y, from a readback),
  and the post-process constant buffers are a shared pool remapped per pass, so the mod reads the
  1x1 target back itself (staging ring, 3 frames late, no stall).
- Auto Exposure (setting label; key ColorGradeEyeAdaptation, field custom_eye_adaptation) (Dec 16, 2026, Spleenczar: at night looking at the sky brightens the image and
  makes black gray): 0xB5910EBC replaced (EyeAdaptation_0xB5910EBC, from Tom's dump in
  G:\Code\Shader-Dumps\ffxiv-modernize). Vanilla: previous = key / last exposure (1 if rate
  >= 1), adapted = previous + (scene - previous) * rate, exposure = clamp(key / adapted, .x, .y),
  cAdaptLumParam = (min, max, rate, key). Setting < 1: exposure' = min * (exposure / min)^s, and
  the previous frame's value is undone with the inverse (^(1/s), s >= 0.01) so the adaptation runs
  as in vanilla. Only lowers exposure (vanilla never goes below min). The game's readback, bloom,
  VFX get the damped value. The target is R32_FLOAT (format 41), so pupils.hpp undoes the damping
  on the CPU (min taken as 1.0, kAdaptationMin) and the pupils follow the vanilla exposure. Tom: at 0 the
  exposure sits at 1.00x day and night (min 1.0 where tested; the old note "Ul'dah 3.0 at noon"
  would mean a higher min there, unchecked); Black Floor Offset -0.02 then too dark, 0 fine; bloom
  weaker in absolute terms (it follows the exposure). Risk: dark dungeons get darker at 0.
- Mapping: scale = clamp((exposure / 2)^strength, 0.6, 1.6) (strength 0..1, default 0.5). Measured
  exposure (Advanced shows it live): bright daylight 1.0 (Limsa day, Garlemald at any time), Gate of
  Nald 1.39 day / 2.69 night, Tuliyollal 1.86 / 3.3, Ultima Thule 2.0, taverns and houses 3.0 (the
  character editor too), Tuliyollal tavern 5.0 at night, Ul'dah streets 3.0 at noon / 3.9 at night.
  The game clamps the exposure per zone, so the range is narrow (about 1 to 5) and some zones never
  change; within a zone day and night work.
- Eye catchlight (sun or brightest light reflected in the eye): dropped (Dec 2026). The game
  already draws a specular highlight in the eye when light shines in (Tom, seen while testing the
  pupils).

### After a game patch
0. `python compare_hashes.py <dump folder> [trace.log ...]`: which hooked shaders still exist in the
   dump and how often each is bound in the traces (named shaders one per line, the generated light
   wrappers and the shader packs as counts, `--all` lists them; run it before rebuilding the packs). `python parse_trace.py <reshade.log> <folder>` writes each trace (one
   frame each) as trace_<name>.txt, one line per draw/dispatch (shaders, render targets, SRVs,
   UAVs, viewport) to grep a pass's inputs and outputs; it lists the traces (log time, draws,
   known areas) and asks for a name for each. Both were used for the Dawntrail benchmark port
   (`../ffxivbenchmark`).
   `python index_shaders.py <dump folder>` writes shaders_index.csv into the dump: per shader its
   type, files (cso/asm/hlsl), cbuffers and their variables, textures, samplers, UAVs, outputs,
   instruction count, and the role / area / mod column from SHADERS.md (known shaders by area;
   add a row there for every shader the mod starts to hook or read). It also lists the hooked
   shaders missing from that dump; the lights and materials come from the packs in
   `build/Release/renodx`, so run it before rebuilding those. For a new chat: Tom runs it after each dump, Claude reads the
   one CSV instead of thousands of files.
1. DevKit: dump all shaders. Disassemble every `.cso` to `.asm` (fxc `/dumpbin`), then decompile the
   ones that work with 3Dmigoto (`cmd_Decompiler.exe -D *.cso`). The full `.asm` set is the
   reference: check every hand ported game shader against it instruction by instruction (3Dmigoto
   can be silently wrong, see the VFX note in the open list).
2. `python asm_to_hlsl.py <asm folder> <out folder> g_LightParam`
3. `python generate_point_lights.py <decompiled folder> <translated folder>`
   `python generate_from_asm.py <asm folder>` (iris shaders, AO masks, rain and snow, straight from the disassembly;
   writes nothing when a shader fails or variants would disappear, `--allow-removals` accepts the latter)
4. Check the hand ported shaders' hashes (sun, tone map, bloom, AO) against the new dump.

### Sky occlusion: normals and AO radius (after 1.4.0)
Idea from the review plus Tom's point that it shouldn't be layered over the AO. The horizon search
runs in slices (4, Performance 2; opposite directions paired), each integrated around the G-buffer
normal (t21, world xyz + 0.5; sky space x = x, y = -z, up = y) with the GTAO slice integral
(`SliceArc`, zenith as the slice axis) and divided by the same slice without occluders: an up
normal gives exactly the old 1 - sin^2 average; a wall facing open ground stays 1. Samples whose
3D distance (horizontal distance, height difference) is inside the AO's effect radius are skipped:
`AoEffectRadius` in ao_full_common.hlsli (shared with GT-VBAO and CORTAO), for CORTAO also its on
screen limit. Verified in game (looks right). Quality 4 vs 8 directions: no fps difference and no
visible difference on a 7900 XTX at 3440x1440 (the search is cheap there; cost sits elsewhere). This stays the GT-VBAO path; CORTAO got the
merged version below.

### Sky occlusion in CORTAO's ray bitmask ("Variante B", Dec 2026)
Design reviewed by Gemini (one round), all points checked against the code before building:
- Order: `sky_occlusion::OnAoMainPassDrawn` now runs before `ao_full::OnMainPassDrawn` (both modes;
  sized from the G-buffer normals). GT-VBAO: `sky_occlusion` (r8 visibility, multiplied in by the
  temporal pass, as before). CORTAO: `sky_occlusion_horizons` writes half res r32g32_uint, per texel
  8 azimuths x 8 bit sine of the highest occluder (`SkyHorizon`); azimuths rotated by
  `SkyAzimuthOffset` per texel and frame (no compass rose around pillars). Shared search in
  `sky_occlusion_search.hlsli` (AO radius skip kept: the height map is 2.5D, bridges/branches/awnings
  would become walls; the screen space sees under them).
- `ao_cortao_main.hlsli` `SkyOcclusion` in `cortao_writeResult`, horizons at t28, sky data at t29:
  for every ray not set in `rayBits`: tangent -> view `mul(ray, tangentSpaceTransform)` (CORTAO's
  `cortao_mul(a, b)` is `mul(b, a)`, the basis is in the rows), view -> world
  `mul(view, (float3x3)m_ViewMatrix)` (CORTAO view space = m_ViewMatrix space, see CortaoViewNormal),
  sky azimuth `atan2(-world.z, world.x)`, elevation sine `world.y`; set the bit if below the
  interpolated horizon. Only rays with world.y > 0 (below is ground bounce in the game's ambient).
- CORTAO's rays have fixed elevations (r = sqrt((i + 0.5) / 16); on flat ground the flattest is 10.2
  degrees): the tested ray is moved within its own ring, r^2 from i/16 to (i + 1)/16 with one random
  value per pixel and frame, which makes the occluded share on flat ground exactly sin^2 of the
  horizon on average and removes the static rings.
- Half res texel: of the two texels per axis towards the pixel the one with the closest linear
  depth (packed mip 0), no halos at silhouettes. Strength and the far map edge fade blend the
  scalar result (`lerp(occlusion, combined, strength * fade)`), the bits stay binary.
- Bent normal (originally omitted): now resolved from `rayBits | sky_hit_bits` into dedicated
  full-res targets when Bent Normals or Specular Occlusion are enabled (see Bent normals Stage 1
  below).
- Verified in game (Dec 2026, 7900 XTX, 3440x1440, range 1024 m): builds with fxc, looks right
  (gullies and the mountain flanks get the sky occlusion, flat sand stays open, no halos at the
  characters), clean log. Cost about the same as the multiplied version, maybe 2-5 fps less.
- Slope Compensation default 3.0 -> 1.0 (Tom's screenshots, sky occlusion ruled out): the enlarged
  discs of surfaces seen at a grazing angle (alpha tested foliage with scattered normals, ledge tops
  and ground in front of a wall) closed all 16 rays: distant bushes black, a wall below a coping
  ledge black. 1.0 is close to GT-VBAO.

### Sky occlusion vs. lights, and downward normals (Dec 2026, B01scout's feedback)
- Trace: the game's AO output (temporal pass u7, layout `(ao, ao, history weight, 0)` per
  0x595895C7's `store_uav_typed u7.xyzw, r2.xxyz`) is read at t1 (`g_SamplerOcclusion`, `.x`) by
  932 of the light pre-pass shaders (they lerp the light by it) and by the material shaders
  (`g_AmbientParam`, ambient). With the sky occlusion multiplied in, lamps got darkened too.
- Now: ao_a/ao_b are r16g16 (x with CORTAO's sky bits, y screen space only), the denoiser and the
  temporal pass carry both, the result is `(AO with sky, AO without sky, weight, 0)`. The generated
  light shaders read `.y` (generate_point_lights.py FixDecompile); without the mod's AO `.y` is the
  game's `.x`. Lights are replaced while the sky occlusion is on (OnPointLightReplace).
- Downward normals: rays below the horizontal get the flat ground's sky occlusion here
  (mean sin^2 of the 8 horizons): CORTAO adds it as an expected value per open downward ray
  (not stochastic bits: a `frac(jitter + ray * 0.618)` stratification was phase locked to
  CORTAO_GOLDEN_ANGLE, 0.382 = 1 - 0.618, and moved all of a wall's downward rays as one block,
  ~17x the variance), GT-VBAO lerps sky/ground visibility by the cosine weighted upper share
  (1 + n.z) / 2.
- Verified in game (Dec 2026): builds, ceilings under cover slightly darker (no longer glowing),
  lamps in caves keep their light.

### Implementation review by Gemini (Dec 2026, after 1.5.4)
All findings checked against the code and fixed: the golden angle phase lock above; the half res
texel choice (`base = pixel >> 1`: the own texel first, it wins depth ties; `(pixel - 1) >> 1` made
even pixels take the texel 2 px up-left on flat surfaces); `ApplyAoModeSettings` via
`on_change_value` and the preset callback of `settings::Use` (on_change runs before the setting's
Write and not on a slider reset); lights replaced only for the sky occlusion return right after
LightMain, PointLightBrdfScale returns 1 for Lambert (t20/t21 aren't pushed then). Checked clean by
the review: transforms and axes, ring jitter, GT-VBAO ground share, the .y rewrite, resource order.
The six shadowless fake specular suns don't read the AO (dumps).

### Vanilla Full (Dec 2026, tester request: Sky Occlusion with the vanilla AO)
- `ao_full_main_xegtao.cs_5_0.hlsl`: the game's XeGTAO main pass (`0xB88AE7DF`, ported from the
  Dec 2026 dump; setup, the first slice and the final combine traced line by line: 6 slices x 3 steps, R2 noise from the
  Hilbert LUT, falloff weight lerped in angle space towards the low horizon, `lerp(len, 1, 0.05)`,
  final power `cConstant0[4].y`, max 0.03) at full res, in the GT-VBAO slot of the full res chain:
  same pyramid (prepass + downsample), same denoise/temporal, sky occlusion multiplied in by the
  temporal pass (the GT-VBAO path; `sky_occlusion_search` only special cases CORTAO).
  Differences to the game's pass: screen radius x2 (constants are for half res), depth and material
  thin compensation from the pyramid (`.y` max per mip; the game reads the sample's material at
  mip 0), the back facing normal bias of the other passes, the result not stored / 1.5 (the game's
  final denoise multiplies by 1.5; the mod's denoise doesn't).
- `ao_full::Enabled()` no longer excludes mode 0: CORTAO, or `custom_ao_resolution != 0`.
  `custom_ao_resolution` is now derived (ApplyDerivedSettings): Vanilla `AOResolutionVanilla`
  (default 0), GT-VBAO the old key `AOResolution` (default 1, users' values stay), CORTAO always 1.
  Vanilla's sky occlusion keys end in "Vanilla"; Vanilla has no Quality/Strength/Radius sliders
  (`ao_vanilla_values`: strength 1, radius 1). Half res Vanilla is untouched (the game's chain).
- Verified in game (Tom, Dec 2026, outdoor stairs on sand, Debug View): builds with fxc, Full looks like
  Half with finer detail at the same brightness, sky occlusion on top as with the other modes, clean
  log. Fps read from the overlay in his screenshots (7900 XTX): Vanilla Half 121, Vanilla Full 106, Vanilla Full + sky
  occlusion (1024 m) 95; GT-VBAO Full Medium + sky occlusion at the same spot 74.

### AO settings per mode (Dec 2026)
Mode specific AO sliders are hidden (not greyed) for the other modes, except Resolution: GT-VBAO's
stays (greyed, tooltip says why) with CORTAO so the sliders below don't jump when switching; Vanilla
has its own (see Vanilla Full). Quality, Strength, Radius,
Sky Occlusion (+ Range, Quality) exist once per mode (`AoModeSetting` in addon.cpp, values in
`ao_gtvbao_values` / `ao_cortao_values`); `ApplyAoModeSettings` copies the active mode's values into
shader_injection after load, on preset changes, on every change/reset and once per frame. CORTAO keeps the old keys,
GT-VBAO's end in "GTVBAO" (default Quality Medium). Sky occlusion is a switch (`AOSkyOcclusionOn`)
plus a strength (`AOSkyOcclusionStrength`, default 30), new keys (the old `AOSkyOcclusion` is
dropped). Debug options are separate switches; `ApplyDerivedSettings` combines them into the shader
encoding (Diffuse BRDF 4 = lights off, point light contact shadows 2 = mask). Toggle dependent sliders (motion blur, contact
shadows) stay greyed out, so their options remain discoverable.

### Film grain after the upscaler (Dec 2026, B01scout)
Trace: tone map 0x85E777EF -> 0xF8F57F0A -> LUT 0x1F264D17 -> copies of image/depth/velocity -> DLSS
(compute 0xCFE32FFF) -> scene copy 0x6CFFD968 into the back buffer. The grain was in the tone map, so
DLSS accumulated it (ghosting, "1:1 fps" look), FSR1 scaled it up. Now `ApplyGrainIntermediate`
(common.hlsli: InvertIntermediatePass -> ApplyGrain -> RenderIntermediatePass, same scale as before)
runs behind the scene copy: `film_grain.ps_5_0.hlsl` on a copy of the image, or in ReShade Before
UI's encode pass (after the effects). `ScenePasses` / `OnSceneToBackBufferDrawn` in addon.cpp hold
both; the ReShade passes are set up on first use.
Sharpening (Dec 2026): AMD FidelityFX RCAS (MIT, ffx_fsr1.h FsrRcasF, license in rcas.hlsli),
`SharpenIntermediate` in the decode pass (ReShade Before UI) or `scene_finish.ps_5_0.hlsl` (with the
grain). The limiters work relative to the peak in the image's 2.2 encoding (HDR goes above 1); the
lobe is applied to the unchanged values. Order after the upscaler: RCAS -> (motion blur, planned to
move here from the tone map) -> ReShade effects -> film grain -> UI. Not Lilium's RCAS (needs her
permission; Tom decided against it).

### Render resolution drops after switching the upscaler (Dec 2026, open, not fixed)
Only with the mod, only after switching the game's upscaler DLSS -> FSR1 -> DLSS and a loading
screen; the game's dynamic resolution option was off. OptiScaler's log showed the input resolution
stepping down ~0.6% every 0.5 s (3440x1440 -> 3246x1359, then settling at 3289x1377), the ReShade
trace confirms smaller viewports (3332x1395, 2902x1215). Likely the game uses the DLSS min/max
render size range (GetOptimalSettings) for its own load control after re-querying it on the switch,
and the mod's GPU time pushes it over the budget (60 fps with forced VSync). Not proven. Workaround:
OptiScaler's DRS min/max overrides (Compatibility); game restart. Documented in the README.

### Cutscene letterbox
Trace (cutscene, 3440x1440, vignette off): the scene is rendered and copied into the back buffer
at full width (`0x6CFFD968`), then both bars are one `draw_indexed(12)` (2 quads) of the generic
sprite shader `0xF902BB07` (vs `0xFF7197B3`) into the back buffer, before the UI. The same shader
draws elsewhere offscreen (576x960, `draw(3)`). `OnDrawIndexedLetterbox` skips exactly that draw
(12 indices, back buffer, pixel shader hash). Verified in game (several cutscenes, menus, with and
without DLSS).

### Code review by Gemini (Dec 2026), verified against the code
Fixed: the sun `0x7C37C5A0` (no fake specular, not underwater, +m_Direction, never reads
m_Position) was a point light; the generator now classifies plain shadowless suns by that and
removes stale files by name. Stale cascade cameras (rows c22-c24 zeroed for uncaptured cascades),
depth-only atlas, one atlas per frame, negative viewport y; far map at least the near map plus an
edge fade; height maps allocated in OnPresent while enabled; AO history_valid (unbound t24 when
not valid); edge pack NaN at center_z 0; ReShade-before-UI back buffer check, runtime list copied
out of the lock, callback GetResourceViewInfo; swapchain cleanup guarded and reused on failure;
sincos register aliasing in asm_to_hlsl.py; generator stops on an unknown G-buffer 1 slot.
Follow-up review of the fixes: no runtime bugs; two script fixes accepted: sincos computes both
results into scoped temporaries when an output aliases the source register (the sort fix failed
when both outputs share it; 2 non-light shaders in the dump have aliased sincos), and SUN_DIRECTION
uses a lookbehind so m_Direction as the first dot() argument matches too. Output unchanged.
Rejected, with reason:
- "r24g8/r32g8 atlases map to depth-stencil formats": `format_to_default_typed` already maps
  r24_g8 -> r24_unorm_x8_uint and r32_g8 -> r32_float_x8_uint; only r16 needs the special case.
- "require viewport.x == 0 and y a multiple of the width": the game's viewports carry a half pixel
  offset (0.5, 2048.5, ...), that would disable the feature.
- "row 3 of the cascade matrix must be (0,0,0,1)": unverified in game, risk of losing the feature.
- Scatter lane utilization: doubling the shadow resolution cost no fps, the horizon search dominates.
- Sky occlusion loaded 9x in the temporal neighborhood: needed for the variance clamp, cached.
- Parenthesizing negations in asm_to_hlsl.py: the generator's direction regexes rely on
  `-g_LightParam.m_Direction`; the change turned 108 point lights into suns.
Open, not changed:
- destroy_resource on loader threads racing the render thread (ao_full game_outputs, sky atlas):
  not observed; a lock in OnPushDescriptors (about 60k calls per frame) costs more than it saves.
- Wrapped suns with fake specular scale o1 (incl. the rim lights) by the sun contact shadows.
- Ideas: normal-aware sky occlusion, depth-aware upsample of the half res result, fewer jittered
  directions per frame (temporal accumulation).
- Answered in game: with the game's vignette option off `0x712EB335` is skipped (ReShade Before UI
  fell back to after the UI). Now hooked on the scene copies `0x6CFFD968` / `0xB0CE42B9` (each
  draws into the back buffer exactly once per frame in all six traces) and `0x712EB335`, first one
  into the back buffer per frame wins (`reshade_rendered_before_ui`, reset at present). Effects now
  run before the vignette. Verified in game: DLSS on/off x vignette on/off.

## Open list

- **Render ReShade before UI** (tester request, replaces Gaolbreak/REST for that purpose): in and
  verified in game (Dec 2026). Setting "ReShade Before UI" (Effects), `OnVignetteCompositeDrawn` on
  `0x712EB335` calls `render_effects` on the back buffer clone (same as the Endfield mod; ReShade
  then skips its own pass at present). Traces (main menu, character select, outside and housing
  with DLSS via OptiScaler, both again with DLSS off and TAA): the back buffer always gets exactly
  this order: scene copy (`0x6CFFD968` with DLSS, `0xB0CE42B9` without; both shaders are also used
  elsewhere in the frame), then the vignette composite `0x712EB335` (once per frame, after the
  vignette mask `0xCDC56365`), then the UI (`0xE66DAE4E` and others). DLSS/OptiScaler runs before
  that (copies to its own resources, cs `0xCFE32FFF`), so the effects see the final full res image.
  Encoding (Dec 2026, B01scout's HDR analysis: 116 instead of 459 nits peak, 0.06 instead of 0 black):
  until the final pass the back buffer holds the game's image 2.2 encoded, 1 = UI white
  (RENODX_INTERMEDIATE_ENCODING); effects expect the swap chain's encoding. The effects now run
  between `reshade_before_ui_decode` and `_encode` (fullscreen RenderPass with state restore,
  reading a scratch copy of the back buffer clone; scRGB or PQ BT.2020 by
  RENODX_SWAP_CHAIN_OUTPUT_PRESET). If the decode pass fails, ReShade renders at present.
  The effects must render on the swap chain's current back buffer: ReShade's `render_effects` uses
  the default permutation only for that resource (runtime.cpp: any other target, even in the same
  format, gets a permutation with color space `unknown`), and effects whose uniforms/techniques
  depend on BUFFER_COLOR_SPACE (Lilium) fail there ("effect permutation defines different uniform
  variables"). scRGB: the game draws into the back buffer itself; HDR10: into an FP16 clone, the
  real back buffer (r10g10b10a2) is only written by the proxy at present. So: game image -> scratch
  -> decode into the back buffer -> effects -> back buffer -> effects_copy -> encode into the game
  image (scratch doubles as effects_copy when the formats match).
  Verified in game (Dec 2026): HDR10 and scRGB, Lilium's HDR analysis compiles and matches on/off
  (HDR10: 939 vs 965 nits peak, 3.05 vs 3.08 avg), UI correct, resolution change works.
- **Fog (Dec 2026, `fog.hpp`, `fog_common.hlsli`, `Fog_0x57A9C406`, `Fog_0xDB1A07BF`)**: in and verified
  in game (Tom, Dec 2026: strength, hue after the 20 % chroma fix). The Endfield mod's "Hue-Preserving Fog" only blends 35 % of the
  unfogged color back in its fog shaders (fixed). FFXIV (Dec 2026 traces, weather switched with the
  Dalamud weather plugin: frames with/without fog draw the same passes): one fullscreen fog pass
  `0x57A9C406` (vs 0x9A5C99E7, draw(4), into the scene target) after the opaque geometry and its
  composites, before water (0x5E653A7C), glass and VFX; t0 depth, t1 sky color (860x360 target of
  0xBA613B73), t2 distance fog LUT, t3 volume map; b1 cFogParam, b2 cExpHeightFogParam, b3 cC2W.
  Output: fog color (unpremultiplied) + opacity = max(LUT distance fog, height fog), so the blend
  is scene * (1 - a) + color * a (not read from the trace; inferred from the output). Second
  variant `0xDB1A07BF` (dump only: no sky texture/volume map, sky gets opacity 1 with a height
  gradient of the fog color). Both hand ported from the .asm (every instruction checked).
  The scene target is sqrt encoded, the game's fog mixes in that space.
  Strength scales the opacity. Hue Preservation: the scene target is copied before the draw (PS
  t20); R = OKLab(vanilla result) lightness with the surface's hue (fully at 100 %) and chroma at
  most 20 % back towards the clear surface (first version: 50 %, Tom's test: pink flowers turned
  "radioactive" at 100 %, 15 % looked good; clear chroma at the fog's lightness reads as neon),
  result clamped to BT.709 >= 0, grey surfaces keep the fog tint; color output solved as
  (R - scene * (1 - a)) / a so the unchanged blend writes R and the alpha channel stays vanilla.
  Sky pixels and a < 0.001 keep the vanilla color. Replaced only while a setting differs from
  vanilla (on_replace). Not covered: ~2100 forward shaders with g_FogParameter (water, glass,
  VFX; inline fog, LUT g_FogWeightLutSampler). If the mismatch shows, the options are a generator
  over those (like the light shaders) or dropping the feature (Tom decides after testing).
  If colors look wrong with Hue Preservation, check the blend state assumption first.
- **Skin transmission: tested and dropped (Dec 2026).** What the game already does (Dec 2026
  dump): materials carry a `ShaderTypeParameter` (structured buffer, index = G-buffer 0 .w * 255):
  LightingType, SubSurfaceProfileID, SubSurfaceWidth, BackScatterPower, UseSubSurfaceRate,
  SubSurfacePower, hair and sheen terms. Skin diffusion is a separable screen space blur of the
  light diffuse (`0x7A648F90`, `0x9A9F3429`, kernel rows per profile in `g_SamplerSubsurfaceKernel`).
  Transmission (Jimenez style): if the baked thickness (G-buffer 1, `r4.x` in the sun shaders) is
  below 1, profile colors at kernel columns 0.875 / 0.90625 / 0.9375 weighted by
  exp2(-(4 t)^2 * (40.07, 10.30, 1.585)), times saturate(dot(N, -L) + 0.3), times BackScatterPower.
  In the sun shaders that term is also multiplied by the sun shadow squared (`r12.x`), and the
  lighting block is skipped for fully shadowed pixels, so the side facing away from the sun gets
  none. A test switch (commit 5d2538f3, reverted) ran the block for shadowed pixels with a
  thickness and left the shadow out of the transmission in `0x9DC59665`, `0xEFF706B6`,
  `0x0E4B9506`: it worked, but the difference in game was marginal (Tom, gpose, backlit), so a
  shadow map thickness version isn't worth it.
- **VFX color clamp: tried and dropped (Dec 2026).** VFX particle shaders (about 2000 in the dump,
  `g_PS_InstanceExtraParameters` with BlendStateType, e.g. the Black Mage fire orbs `0xA6445174`,
  `0xAFEEED16`, `0xD7CC9D75`) clamp their premultiplied color per channel (`mov_sat` / `mul_sat`)
  before blending into the FP16 scene target. Unclamped, the colors are authored far above 1 and
  many effects use screen-style blending (`src + dst * (1 - src)`): above 1 the destination factor
  turns negative and the brightest core goes black. A hue preserving limit at 1 (max channel) looked
  identical to vanilla in game, so not worth patching 2000 shaders. Follow-up DevKit test: the clamp
  only cuts small parts (cores, trails); `g_PS_InstanceExtraParameters.BlendStateType` > 0 marks the
  soft glow quads, but unclamping only those (x2) shifted the orbs to blue white (the destination
  factor goes negative, screen-style blending), so BlendStateType > 0 is not "purely additive". The
  only way left would be reading the bound blend state per draw in the addon plus patching all
  variants (e.g. DirectXShaderPatcher); not worth it for what the clamp actually cuts. 3Dmigoto traps found on the way:
  `cb[0].yyyz` (CalculateColor for rgb, CalculateAlpha for a) was decompiled as CalculateColor for
  all four channels (alpha ignored, whole particle quads visible), and input masks narrower than
  float4 (TEXCOORD1 .xy) came out as float4. Compare every instruction against the .asm before
  trusting a decompiled game shader.
- **Camera / object motion blur split (Dec 2026, Red's request, `motion_blur.hpp`,
  `motion_blur_camera.cs_5_0.hlsl`)**: the game's velocity buffer comes from compute `0x4C699FFE`
  (full res, b0 g_CameraParameter, b1 g_ScreenParameter, b2 g_VelocityParameter, t0 depth, t1
  G-buffer 4, u0 velocity): G-buffer 4 .xy is the object velocity of moving objects (|x| >= 65504
  and y == 0 marks "none"); those pixels and the sky get the camera reprojection
  (m_ProjToProjPrevMatrix c48-51, + m_JitterVelocity c58, * (0.5, -0.5), * dynamic res scale).
  Checked against the .asm. Behind it the mod writes the camera reprojection for every pixel into
  its own r16g16_float texture (game buffer untouched), pushed to the tone map at t22 (unbound in
  on_drawn). Blur vector = camera * Camera + (velocity - camera) * Object; static pixels give exactly
  0 object part. The object velocities in G-buffer 4 include the camera's motion (TAA/AO temporal
  reproject with them alone): verified in game (Tom, Dec 2026), with Camera 0 a standing character
  stays sharp while the camera turns, moving objects still blur. ShaderInjectData grew to 68 floats.
- **Light shafts (Jan 2027, `light_shafts.hpp`, `light_shafts*.hlsl*`), stage 1**: the game computes every frame which
  parts of the air the sun reaches and shows nothing of it. `0x2C139559` (cs) writes a 240x96x128 volume (1 = lit)
  from the cascades and last frame's volume, `0xDF1B2974` blurs it back into the latter (the mod reads that one: t0 of
  the first pass), `0x1A231D9C` would add it up, but ran in none of 54 traces. The volume pass comes directly before
  the fog in 52 of them. Slices: uv.z = sqrt((view distance - 0.5) * InvShadowDistance), a reach of 300 and 450 m
  in the log.
  Behind the fog draw the mod adds the lit air up along the view (`light_shafts_integrate`: clear air 0.002 per
  meter, at most 0.005 more from the game's height fog, from the distance on where that starts) and puts the light over the scene in linear colors
  (`light_shafts`, Henyey-Greenstein 0.6). Color, direction and the camera come from the sun light draw, copied on the
  GPU (`core/copy_constants.hpp`, shared with the parallax shadows); the sun variants without shadows don't count.
  Under water the game draws another fog, without shafts. Water is drawn before the fog and gets them, hair, glass
  and effects come later.
  Outside the game: open sun within 1 % of the formula, full shade leaves the picture alone, no NaNs, 0.4 to
  0.5 ms at 3440x1440 (RX 7900 XTX, scene in RGBA32F). Tom (Jan 2): works; 100 was too strong, so `FULL_STRENGTH`
  halves it (100 = the old 50). He finds it a bit like light haze and leaves it at 0 himself: the light is only added, also
  where nothing casts shadows. Debug View writes the constants to `ReShade.log` (register list in
  `light_shafts.hpp`). Ideas for stage 2: darker fog in the shade instead of light on top (less haze), strength per
  weather, steadiness; stage 3: an own, finer march.
  Balthasar's review (Jan 2), all six points checked and fixed: Preset Off left the shafts and their Debug View on (and
  Water Reflections, missing there for longer); the present of another window dropped the light in the middle of a scene;
  `CopyConstants` only checked the size of the buffer, not the part bound; the log wasn't always written again; surfaces
  closer than 0.5 m got the light of the whole first slice; the height fog counted from the camera on, while the game
  starts it at 300 m in clear weather and 20 to 50 m in fog and rain (log). That made near air too hazy. Clear air went from 0.001 to
  0.002 to keep the strength Tom had tested. Tested again by him: fits. Left out on purpose: the game's floor of the transmittance and the later
  start of its own sun glow.
- **Bokeh depth of field (Jan 2027, `postprocess/dof.hpp`, `dof_*.hlsl`), stage 1**: replaces both of the game's
  chains (listed in `dof.hpp`; cutscenes: strength around 0.5 in the alpha, group pose: signed strength, color cut
  at 10). With Bokeh the game's blur draws between the first pass and the composite are skipped and the mod draws
  the composite. The scene holds square roots of
  the colors, the discs are added up in linear light. Passes before it: half res prefilter (the closest of four pixels decides the coc) with 5 mips,
  largest radius per 16x16 tile, dilation of the near radius, gather of up to 5 rings (120 samples) into two layers
  (behind, in front with coverage). Tested outside the game: a white picture stays white, a small light keeps its
  energy. In the group pose at 3440x1440 (RX 7900 XTX): 0.46 + 0.16 ms instead of the game's 0.31. Radii are
  shares of the picture's height (`CUTSCENE_RADIUS`, `PHOTO_RADIUS`): at Bokeh Size 100 as wide as the game's
  blur (its offsets were read at runtime, see the comment there), the default by Tom's choice (270 looked good to
  him too). In cutscenes weather has no strength of its own and blurs like what is behind it. Known: behind the
  soft edge of something in front the surroundings are only estimated; a bright lamp hidden there leaves faint traces (lights count less in the estimate). Bloom is taken from the sharp picture. Ideas: blades, highlight strength,
  smoother front edges, more samples in the group pose.
  - **Lens Shape (Jan 2, 2027, `DOF_OVAL` / `DOF_DONUT` in `dof_gather.hlsli`)**: anamorphic ovals (the rings half as
    wide) and the rings of a mirror lens (a hole of half the radius, `RingCoverage`), each with its own shaders
    (`dof_gather_*_oval`, `_donut`). Both lie inside the circle, so the radius per tile and its dilation still fit. Eight
    rings of samples (288) instead of five for sharper edges.
  - **Bokeh Size up to 1000 (Jan 2, 2027)**: at 400 a cutscene's discs behind the focus have a radius of at most 14 half
    res pixels at 1440p, too small to see a shape. Discs over 64 half res pixels read up to half a mip coarser
    (`GatherLevel`) and get more rings from 113 (circle) or 181 on, else a lamp shows the rings of samples. This also
    changes the circle, above about Bokeh Size 330 in the group pose at 1440p.
  - Both outside the game, with the compiled shaders: one light (radius 6 to 196 half res pixels) keeps its energy
    within 3 %, a white picture stays white, also next to something sharp. Gather at 3440x1440 (RTX 4090, everything
    blurred): circle about 0.25 ms, oval and ring 0.5 to 0.9, at radius 196 about 0.9 for all. Tested in
    game: the oval and the ring stand out clearly.
  - **Veil or lens (Jan 2, 2027, `dof_share.hlsli`, `dof_focus`, cutscenes only)**: some shots (Lv. 97 "The Land of
    Levin", chain 0x8B24E473 -> 0xA844A267 -> 0x5230A842, far only) have a weak strength everywhere, 15 to 30 % by
    an estimate from screenshots, and nothing in focus. The game blends its blur with the strength as the share, so it
    hardly shows; our discs replaced the sharp picture from a radius of 1.5 half res pixels on, so everything was
    blurred, more with a larger Bokeh Size. Blending all weak strengths like the game made every other cutscene look
    like vanilla (Tom), since the game rarely goes higher. So `dof_focus` (one group, 128x128 samples of the half res
    strength, a histogram of 64 strengths) writes for each strength how much the discs replace: fully if at least 4 %
    of the picture is sharper by 0.16, not at all below 0.5 % or 0.04, and always from a strength of 0.6 on. The rest
    is a veil: share = strength, in the square roots like the game (in linear light a lamp's sharp rest stands out).
    Nothing carries over between frames, so cuts switch at once. Outside the game: with a quarter of the picture sharp
    the same as 1.17.0 from a strength of 0.2 on, no jumps while the sharp part leaves the picture, 0.06 ms. In game:
    figures keep 93 to 101 % of vanilla's detail at Bokeh Size 100 and 400; Tom: looks good, also the scene with a
    real focus. The group pose is untouched (same compiled shaders), there the player sets the focus.
    Balthasar's review, checked: the samples were shifted in x only, so a level edge (2 % of the picture sharp) changed
    the share by up to 32 points from one pixel to the next, now in both directions and at most 7. Known, left as it
    is: a veil in front of the focus is blended in linear light (`dof_gather` only keeps color and coverage), lamps there
    have a brighter halo than behind it, textures look the same; and between veil and lens it is blurred a bit more
    than `DofShare` says (the surroundings fall back to the front's own color). Neither was seen in a cutscene. A small
    sharp figure (1 % of the picture) doesn't count as a focus. The front's share costs at most 0.08 ms in the gather
    (3440x1440, all in front, Bokeh Size 400); one filtered sample instead of two loads was slower (0.50 to 0.45 ms).
  - **Full Resolution Edges (Jan 2, 2027, `DofCutsceneCoc_0x8B24E473`)**: in cutscenes everything sharp in front of a
    blurred background had steps of two pixels, with the game's blur too, DLSS on or off. `0x8B24E473` takes the distance
    from a half res view depth (`0x56524F7F`: full res depth t0, and the closest of four from `0x18A005E9`) with a linear
    filter. Now it reads that t0 itself, with a copy of `cViewDepthFactor`. That depth starts as a copy of the scene's
    (`0xC47369C6`) and gets water, hair and glass, so the half res one isn't needed. If the capture is missing or its size
    differs from the color's, the game's shader draws. Outside the game, with the game's compiled shaders and two edges
    as in Liam's screenshots: amplitude of the two pixel steps 0.35 and 0.40 px with the game's mask (0.30 and 0.44 in
    the screenshots), 0.00 with the new one. In game with Bokeh (Liam, Erenville cutscene): the edges are gone, 0.30 and
    0.29 px without, 0.08 and 0.06 px with it, as without depth of field. Gone with the game's blur too (Liam, by eye).
    The group pose (`0x0AE6FB29`) reads a raw depth, not the packed half res one, and Liam sees no such edges there; the
    size of that depth isn't confirmed (no trace).
  - **Background alone (Jan 2, 2027, `DofMergeBackground`)**: in a half res pixel with something sharp the closest
    decided, so its color got into the blur behind it (an edge up to 2.4 px wider) and narrow gaps stayed sharp (80 % of
    the background between strands 2.5 px apart). The prefilter now also writes only what is behind the focus,
    premultiplied with its coc, with mips of its own; the gather blurs that. In the same test the edge stays within 0.05 px
    and no gap stays sharp; a white picture stays white and a light keeps its energy, the group pose too. No measurable
    cost (RTX 4090, 4.9 megapixels, 0.27 ms before the composite at radius 34). Vanilla's own quarter res blur still has
    that halo.
- **Motion blur after the upscaler: decided against for now (Dec 2026).** It runs in the tone map
  (`Tonemap_0x85E777EF`, `ApplyMotionBlur` on scene linear HDR), so before DLSS, which accumulates
  the blurred image. Tested with DLSS and FSR1 (fast camera turns, hair, grass, railings): no
  visible streaks or flicker, so it stays. Moving it would mean output resolution (about 2.25x the
  pixels with DLSS Quality, roughly 1 to 3 fps, not measured), velocity and depth read upscaled from
  render resolution (less exact edges), and display linear instead of scene linear input. Revisit
  only if someone reports smearing with DLSS. Order would then be: RCAS, motion blur, ReShade, grain.
- **Settings menu (Dec 2026, `menu.hpp`)**: pages instead of one long list, since
  Dec 29 as tabs on the left (horizontal ones made the window wider with every page). The table
  `menu::kPages` has each tab's name, tooltip and the settings' sections it shows. A search
  over label, section, tooltip and key, flat section headings, and an info page (`DrawInfo` in
  `ui/info_page.hpp`: GPU, NVIDIA driver, resolution, display HDR on/off, output, tone mapper, the brightness
  values the shaders actually use, versions of the addon (release version or "dev build"), ReShade, Dalamud and DLSS, "Copy all" for
  bug reports). Search, info table and the overlay wrapping after Rat's Endfield mod (github.com/ItsTheSewerRat/renodx,
  endfield-unified, MIT), the layout is our own by now. The controls stay RenoDX's own: the menu only wraps each setting's `is_visible` and swaps
  the overlay callback (`menu::Use` after `settings::Use`), drawing `settings::OnRegisterOverlay`
  twice: once for the header (presets + Settings Mode only), once with presets off for the page.
  A new section needs its tab in `menu::kPages`, otherwise it lands on the Info page. Performance has
  to stay the last one (`PERFORMANCE_PAGE`). The sliders get the width the page's longest label
  leaves (5 to 20 times the font size): keep labels at about 22 characters or less, so that a
  window of about 620 px at font scale 1.5 still shows the reset buttons.
  Debug views only run in the Advanced mode (`ApplyDerivedSettings`): a new one binds a menu value
  there, not the shader data, else Simple can show it without a way to turn it off.
  Selected preset: RenoDX's settings::Use always starts on preset 1. `OnPresetChanged` stores
  `preset_index` as `SelectedPreset` in the `renodx` config section; DllMain restores it after
  settings::Use (Off runs OnPresetOff, presets 2/3 are loaded), same as Rat's Endfield mod.
  Only with the global setting Remember Last Preset (off by default since Dec 2026: users use preset
  1 as their everyday preset and 2/3 for special scenes, as in other RenoDX mods).
  Preset hotkeys (`ui/presets.hpp`: `DrawHotkeys` on the Info page, `OnReShadePresent`): virtual
  key | 0x100 Ctrl | 0x200 Shift | 0x400 Alt, stored as PresetHotkey0..3 in the renodx section;
  `SwitchPreset` takes RenoDX's own path (Off callback or LoadSettings, then OnPresetChanged).
  Quiet while the menu's text fields have the keyboard (`menu::text_input_tick`, 200 ms).
- **Update check and release version (Dec 17, 2026, `update_check.hpp`)**: opt-in, Tom's design.
  Until answered, the Info button carries a yellow dot with "!" (`menu::info_badge`) and the top of the
  Info page asks "Check for updates?" with Yes/No; the answer is stored as `UpdateCheckAsked` /
  `UpdateCheck` in the `renodx` config section (global, not per preset, untouched by Reset All),
  then the question becomes a checkbox. With Yes, `Start` (from OnPresentAlways, a no-op after
  the first call) runs one background thread per game start: WinHTTP GET of
  api.github.com/repos/ELITExTB/renodx/releases?per_page=100 (all releases, not releases/latest:
  the fork also has Evercold releases), the newest `ffxiv-vX.Y.Z` tag_name that is not a
  pre-release wins (test releases as pre-release never reach players). A newer version
  than our own puts a green dot on the Info button and "vX.Y.Z available" plus a button to the
  release page; failures show only a grey "Couldn't reach GitHub" with a Retry button on the Info page. The thread
  holds a module reference (GetModuleHandleEx + FreeLibraryAndExitThread; its work sits in its own
  scope because that call skips destructors). Own version: the release workflow writes
  `release_version.h` (`#define RENODX_FFXIV_VERSION "X.Y.Z"`, git-ignored) before the build;
  without it (local builds) the Info page shows "dev build <file version>" and never the green dot.
  To try the green dot locally, create that file with an older version and build.
- **Bent normals + specular occlusion + character Multi-Bounce AO**:
  - **Stage 1 (world, done):** Full-res bent normals in dedicated `r8g8b8a8_unorm` targets
    (`ao_full.hpp`, leaving `result`'s `.x/.y/.z` AO channels untouched), produced by both CORTAO
    (including sky occlusion via `rayBits | sky_hit_bits` in `ao_cortao_main.hlsli`) and GT-VBAO
    Full (slice sector direction integral in `ao_full_main.hlsli`), filtered through
    `ao_full_denoise.hlsli` and `ao_full_temporal.cs_5_0.hlsl`, and bound at `t23` of
    `Composite_0x3ED01E99` to steer the diffuse SH probes, bend rough cubemap reflections by
    `roughness^2`, and apply cosine-cap cone specular occlusion to cubemap IBL.
  - **Stage 2 (characters / material shaders, done via external `.pak`):** All 3,997 character /
    object pixel shaders reading `g_AmbientParam` + `g_SamplerOcclusion` (excluding `0x3ED01E99`;
    32 overlap with `irises` and keep `CUSTOM_PUPIL_SCALE`, 3,885 carry the Jimenez multi-bounce
    flag and 112 fallback variants omit it) are disassembled in memory from CRC32-verified `.cso`
    bytes (`d3dcompiler_47.dll`), translated via `asm_to_hlsl.py` (bit-exact DXBC `SHEX` literals,
    fixed nested cbuffer struct offsets, `swapc`), patched against `ao_bent_common.hlsli`, compiled
    offline by `scripts/build_material_pack.py`, and packed into a single Windows-LZMS compressed
    `RXMP` v4 archive `renodx\ffxiv-materials.pak` (~33 MB, `pack_type = 1`). `shader_pack.hpp` (shared by both `material_pack.hpp` and `light_prepass.hpp`)
    links `Cabinet.lib` directly (no `LoadLibrary` inside `DllMain`) and validates
    magic/version/pack type/ABI/CRC32/entry count/contiguous coverage/DXBC headers/flags before callers
    check hash collisions and touch `custom_shaders`; `material_pack.hpp` binds
    `ao_full::MaterialBentNormalView(cmd_list)` at PS `t24` (max native slot is `t22`).
    Character SSR is intentionally excluded.
- **Sky occlusion**: in and verified (see Architecture); defaults strength 0 (off), range
  256 m; open: interiors with sun cascades. FFXIV shadow facts (BetterShadows, facts
  only): cascaded sun shadows, up to 5 split distances with blending, 512-4096 resolution, depth
  formats, texture groups Global (4), Near (5), Far (20, probably local lights), Distance (5).
- **Parallax**: in and verified as a shader pack, see Architecture. Rain puddles
  and snow follow its height map, see Follow Relief.
  Tried and dropped (Dec 2026): a recipe for the separate DirectXShaderPatcher addon
  (github.com/Izueh/DirectXShaderPatcher, runtime DXBC patching, MIT), removed again in git history
  (commit 40c9a08f has the working version). It swapped constants only: `mad r, r, l(42), l(8)`
  (steps), `lt r, mip, l(3.5)` (cutoff), `add r, mip, l(1, -0.5)` (step divisor; layouts zw, yz, xy),
  `mul r, r, l(1/3)` and `mad r, -r, l(2/3), l(3)` (fade range); exactly one of each per POM layer
  in all 1104 asm variants. Pitfalls: the fade is an unclamped smoothstep of t = (mip - 0.5) / 3, so
  only its range may change, not its start; DXP 0.11.1 emits float env variables in
  `immediates_f32` as 64-bit integers, so values must be literals. Result with 16/64 steps and cutoff
  4.5: works, but the gain is minimal; the POM quality is limited by the height data itself.
- **GI (experimental, Dec 2026, `gi.hpp`, `gi_*.hlsl`)**: working, off by default.
  Where: the game gathers all diffuse light in one buffer (`g_SamplerLightDiffuse`); the background
  composite `0x3ED01E99` (fullscreen, every frame in all traces, drawn twice) computes
  albedo * (light diffuse + SH ambient * AO) + specular and writes sqrt(color) * m_Misc2.x into the
  scene target; the character composites read the light buffer afterwards too. So the bounce light
  is added into the light buffer (t3) right before the first background composite (ONE + ONE
  blend), no material shader changes. Light source: the scene target copied
  at `0x749A1AA3` (adds the bloom, so the copy has none), decoded with the current m_Misc2.x.
  Passes at the composite (its b0/b1 rebound to the compute stage, t5 G-buffer world normal + 0.5,
  t10 view positions): gi_main (half res, visibility bitmask after Therrien et al. 2023: 32
  sectors per slice around the projected normal, front/back horizon with 0.5 m thickness,
  previous frame's color reprojected with m_ViewToViewPrevMatrix and m_ProjectionMatrixPrev,
  weighted by sector share, cosine and the sample's facing; x pi/2 so uniform radiance L gives L
  = the light buffer's units), gi_temporal (history if the reprojected view distance matches
  within 5 %, weight 0.9), gi_spatial_a/b (5x5 a-trous steps 1 and 2, distance and normal weights,
  b applies the strength), gi_composite (bilateral upsample). The character preview's own
  composites are skipped by the size check against the scene copy.
  Second version (Dec 2026, after outdoor tests): gi_prepass gathers per half res texel the view
  position + octahedral packed view normal (R32G32B32A32) and the reprojected previous color
  (R16G16B16A16), so gi_main, gi_temporal and gi_spatial read only small half res textures (before:
  full res view positions, G-buffer and the scene copy with a reprojection per sample). gi_main
  marches in half res texels; slices per frame 1/1/2, steps per side 6/10/12; step offsets from an
  R2 sequence (+ golden ratio per side and frame) instead of a second IGN: both from IGN tied the
  step offsets to the slice angle and gave rings around objects in the debug view. Temporal
  weight 0.93. Outdoor results before (strength 500, Medium, 4 m): walls and doors facing the sunlit
  ground +3 to 8 %, slightly warm/green; ground under open sky unchanged (sky gives no GI, the
  game's ambient covers it); about 81 -> 71 fps.
  Test of the second version (Tom, same spot, defaults): about 87 -> 80 fps (~1.0 ms instead of
  ~1.7 ms), rings in the debug view gone, no visible regressions; effect similar (door +3 %,
  sunlit lamp base +12 %, ground unchanged).
  Review (Gemini, Dec 2026), fixed: horizons had the opposite sign of the normal angle (side +1
  must map +front, -1 -back, as ao_full_main; tilted normals lost up to ~90 % of the light, only
  camera facing surfaces were right); missing slice Jacobian |sin| of the angle to the view and
  pi/2 instead of pi (uniform light gave 0.64 L at grazing normals, now exactly L: checked
  numerically); sector ends rounded instead of ceil; geometry as R32G32B32A32_UINT (normals packed
  into float bits hit NaN/denormal patterns); temporal reprojection without the half pixel offset;
  upsample falls back to the closest tap instead of black and weighs normals; sky pixels discard;
  scene copy only from targets of last frame's composite size (the character preview's earlier
  draws reallocated it every frame and the GI never started while the window was open); composite
  SRVs unbound before the light buffer becomes the render target; RTV retried after a failure;
  CS shader and t0-t2 restored; textures and the light buffer reference freed when GI is off;
  CopyResource only for single mip/slice/sample targets; GI debug view also in the grading pass
  (LUT); normal^8 as multiplies; FastAcos for the horizons; back facing normals bent to the view.
  Hotkeys: capture cancelled when its page isn't drawn, the bound key doesn't also switch,
  UTF-8 key names, quiet while any overlay text field is active (reshade_overlay); SelectedPreset
  also written at start with Remember off. Escape cancels a hotkey capture, but ReShade closes its overlay
  on Escape too: a Cancel button next to the capture keeps the menu open.
  Second review round (Gemini): all fixes confirmed; fixed two more: sky texels are skipped in the
  upsample fallback (alpha 0 could beat a far surface), and back facing normals are bent with a
  small bias (exactly opposite the view gave normalize(0); same fix in both AO main passes). Not done (ideas): neighborhood clamp / normal check in
  the temporal pass, disocclusion test for the reprojected light, 3x3 a-trous, mips for long
  steps, slice direction without the unprojection (assumes the view space axes).
  Test after the fixes (Tom, garden, Medium, 4 m): door / steps / wall +3 to 5 % at strength 150,
  +6 to 11 % at 300, +9 to 18 % at 500; lawn under open sky unchanged; fireplace now visibly
  tints its surroundings red. Default strength 200. Cost unchanged (~1 ms).
  Spatial filter since then: three 3x3 a-trous passes (steps 1, 2, 4; kernel 1 2 1) instead of two
  5x5 (27 instead of 50 taps per texel, radius 7 instead of 4 texels). Temporal ghosting checked by
  Tom (walking past a sunlit wall, spells): barely visible in the debug view only, so the temporal
  ideas stay open.
  First test (Tom, Dec 2026, house interior with fireplace, strength 200, radius 10 m): works,
  debug view plausible, but in the image barely visible (mean +0.1 of 255 on vs off). Estimated
  from the screenshots: bounce light about 0.005 in light buffer units at the walls, times dark
  albedo; physically right for a dim room, the game's SH ambient dominates. Strength max raised to
  1000 % to find a visible default. Cost there: about 81 -> 70 fps (radius 10 m, Medium).
  Open: tuning (strength vs the game's SH ambient, which already holds some bounce), noise,
  cost, CORTAO based variant, sky light for open directions (now 0: the game's ambient covers it).
- **Cubemap ambient link (Endfield mod): checked and dropped (Dec 2026).** Endfield multiplies
  its cubemap reflections by 0.25 + 0.75 * ambient luminance. FFXIV's background composite
  `0x3ED01E99` already damps them three ways: the cubemap is combined with the probe's SH in the
  reflection direction (bakeLightRate, reflectionScale/Offset), the result is multiplied by
  0.35 + 0.65 * saturate(sum of the light diffuse buffer), and by the AO squared (ssaoMask,
  g_SamplerOcclusion .x, plus 1 - .w). Only conceivable knob: that 0.35 floor; would need the
  550 line composite translated from the asm (3Dmigoto breaks its indexed cbuffer loops). Tom: not
  worth it unless reflections in shade show up as a problem.
- **SSR** (after AMD FidelityFX SSSR, MIT; in progress, Dec 2026). Plan: hit the world's specular
  in the background composite `0x3ED01E99` (where the cubemap reflection is formed, see the
  cubemap ambient link note above) and replace the cubemap term where the SSR ray hits; SSSR's
  wave intrinsics/denoiser need an SM5 rewrite (fxc, D3D11). Step 1 done: `Composite_0x3ED01E99`
  translated from the asm with `asm_to_hlsl.py` (extended: indexable temps `x0[...]`, `continue`,
  `imul` low result; 3Dmigoto mangles its dynamically indexed g_AmbientParamArray loop), two
  6 decimal literals restored from the 3Dmigoto text (2.3561945, 0.333333343). Replaced only with
  the A/B switch "Replace Composite (Debug)" until SSR drove it (switch
  removed on Dec 29, 2026); must look identical.
  First A/B test (Tom, rainy plaza with an aetheryte): 69 -> 36 fps with the copy; the visible
  differences in the screenshot diff were rain, the animated aetheryte and the steps it lights
  (no proof of a translation error yet). Suspected fxc flattening the ifs (the asm has real
  if_nz branches): the translator now emits [branch] on every if. Retest: still slow, and a calm
  A/B showed walls/steps (not floors) differing. fxc's listing (/Fc, Tom) had ~12k instructions:
  every dynamic read of g_AmbientParamArray (cb2) became a compare/mad select chain over all rows,
  CB2 declared immediateIndexed. Test series compiled by Tom (fxc 10.1, /O3 /Gec): a plain int
  index -> dynamic `cb2[r0.x + 14]`; an index that passed through a float register
  (asfloat(int) ... asint) was even constant-folded to 0 (fxc treats the small int as a denormal
  float and flushes it); a loop counter kept in a float register -> select chain. Int variables
  alone did not help (still ~12k). Second series (fxctest3, both Tom's SDK fxc and the one in
  renodx\bin, with and without /Gec: all identical): the trigger is asuint()/asint() on a
  dynamically indexed cbuffer value. The same loop without the bitcast compiled to 16 slots with
  `cb2[r0.z + 14]`; masking/min on the index, a struct of float4 rows: no help. Fix: the cbuffer is
  declared with its real types (AmbientProbe struct, env_space_type uint, param_num uint), so no
  bitcast is needed; plus int probe indices and the material index. Result: still 6203 slots, a
  typed uint read of a dynamically indexed cbuffer chains just the same (float reads alone are
  fine). Final fix: composite.hpp copies the probe part of b2 (64 x 192 bytes after the 64-byte
  header, honoring a D3D11.1 constant offset) into a structured buffer at PS t20 before the draw;
  the shader loops over that (loads are always dynamic), the header stays in the cbuffer.
  fxc listing: 432 slots (game's original ~600). Verified in game (Tom): A/B identical, fps equal.
  Stage 1 built (Dec 2026, untested in game): ssr.hpp. Before the first background composite
  (same hook as the GI): ssr_trace (full res, one mirror ray per pixel below Max Roughness,
  perspective correct screen march against the view positions, hit = farther than the surface by
  less than max(0.25 m, 3 %), 5 bisection steps, back face reject, previous frame's scene color
  reprojected at the hit surface, confidence faded at screen edges / ray end / roughness limit)
  writes mip 0 of an rgba16f pyramid (premultiplied) and a blur level (cone of the composite's
  cubemap mip (1 - (1 - r)^2) * 6 on an assumed 128 texel face, as pixels at the hit distance);
  ssr_downsample builds mips 1-5. The composite (ssr_sample.hlsli, t21/t22 bound by composite.hpp)
  reads the level with manual bilinear per mip and replaces F * env * (0.35 + 0.65 diffuse) by
  F * ssr where it hit; specular occlusion and specular color stay. Roughness = G-buffer 1 .y pulled
  to 0.2 by wetness (.w), as the composite. Refactors: the previous frame's scene copy moved from
  gi.hpp to scene_color.hpp (shared by GI and SSR), the compute state save/restore to
  compute_backup.hpp. Settings: SSREnable, SSRStrength, SSRQuality (16/32/64 steps),
  SSRMaxRoughness (0.5), SSRDebug (only the reflection). First test (Tom): works, reflections
  visible on the neon tiles, the rainy hall and the wooden floor; about 5 to 10 fps on Medium. Bug:
  with GI on no reflections: the GI's light buffer draw unbinds the composite's PS views before
  SSR read them; fixed by running SSR before the GI. Tom: the game has its own SSR ("Real-time
  Reflections"; the wooden floor's fireplace reflection vanishes with it off). Traces (indoor and
  water, option on/off): after the composite 0x9BDF8B36 (normal + roughness), 0xDA88B885,
  0xD6B8B50C (Hi-Z trace), 5x 0x3F769FD2 / 0x1EEB542F (blur mips), 0x047B47EE (clear), 0xBE761260
  (resolve by roughness), then 0x79367196 blends the result onto the scene target; water
  (0x5F3C7F36, 0x5901A900, 0x9A2EEC52, 0x264796FF, 0x8DBE0BBF, 0xC2857DD3 tessellated) reads only
  the normal buffer. With the mod's SSR run this frame the blend 0x79367196 is skipped (else double
  reflections); the game's trace still runs (could be skipped too for performance, untested).
  Tom's comparison: the mod's SSR looks better in Solution Nine and on metal (cubemap -> real
  reflection), the game's only at grazing angles on floors (softer, more complete). Grazing fix:
  every crossing behind a surface is bisected (6 steps) and accepted if within the thickness there
  (one long step used to overshoot the thickness and count as passing behind); steps spaced
  squared (denser near the start).
  Review by Melchior (Gemini, Dec 2026), applied:
  - blur level: the old cone (0.0123 rad * 2^cubemap mip) put a mirror at mip 3.7 and r >= 0.15
    at mip 5; now 0.15 * r^2 * lerp(0.25, 1, N.V) over the virtual image distance (camera to
    surface + surface to hit), log2(1 + px); misses write min(12 r^2, 2) so isolated misses on
    rough surfaces read their neighbors,
  - ray end fade by world distance (was the screen fraction of a 200 m ray: faded hits at 10 m),
  - depths in clip w (1 / w linear across the screen, no sqrt), thickness growing with the ray's
    travel as in 0xD6B8B50C (soft 0.15 + 0.04 d to 0.45 + 0.08 d, into the confidence), origin
    biased along the normal, first 2 px skipped, t^1.5 steps, back face limit 0.05, a direct hit
    after passing behind an object accepted, screen edge fade 0.05, Max Roughness default 0.65,
  - reflection normal from G-buffer 4 where the game's SSR (0x9BDF8B36) takes it (G-buffer 4 .w
    <= 0 and G-buffer 1 .x < 1): a smoother second normal (untested whether it is one),
  - composite: the specular occlusion r2.w (SSAO squared, sky occlusion) applies to SSR hits only
    by roughness (lerp(1, r2.w, r)); linear clamp sampler at PS s10 for the pyramid (hardware
    trilinear, no mip edge drift),
  - the game's own SSR chain (0xDA88B885, 0xD6B8B50C, 0x3F769FD2, 0x1EEB542F, 0xBE761260,
    0x79367196) skipped entirely while the mod's ran (the trace showed only the chain reads its
    targets; 0x9BDF8B36 stays for water),
  - D3D11StateBackup / ComputeBackup keep D3D11.1 constant buffer offsets, ComputeBackup saves all
    CS constant buffers and the live CS UAVs (not ReShade's tracker), and copies PS b0/b1 with
    offsets; the graphics state backup only around the GI's draw (SSR is compute only),
  - scene_color invalid after a frame without the bloom draw (loading screens), composite copies
    a smaller b2 partially, ssr::CompositeViews checks the device.
  Not taken: 3-frame resize recovery tweak (rare), tent filtered pyramid (stage 2 replaces it).
  Tom's test: clearly better (Solution Nine, metal, rainy hall); at steep grazing angles vanilla's
  fireplace glow on the wooden floor is still longer and softer. Review round 2 (final): vanilla
  traces one mirror ray too, but blurs with 5 cascaded Gaussians and mips up to 6 for long rays;
  our grazing narrowing shrank both axes, a real lobe narrows across and stretches along the
  surface (~1 / N.V). Applied: 5 tap stretch in ssr_sample.hlsli along the view normal's screen
  direction (graze = saturate(1 - 2.5 |N.V|), 120 r^2 px, level >= 1; no depth weights), G-buffer 4
  normal also rejected when cleared (0, 0, 0), ray skipped when its start is at the near plane.
  Backups audited clean. Tom's test of the stretch: the wooden floor now shows the long soft
  fireplace glow, the character and the aquarium ("einfach gestört"); cost 79 -> 74 fps (High,
  3440x1440, house). Stage 2 notes from the review:
  (a) Hi-Z: mip 0 = surface ? 1 / max(depth, 1e-4) : 0 (max over 2x2 = closest, sky ignored),
      R16_FLOAT, plain dispatches; odd sizes conservative (3440x1440: mip 4 215x90, mip 5 107x45:
      fold in p + 2 at the last column / row / corner); R16 rounding: keep the origin bias and
      cross the first mip 0 cell before testing; a mip 0 hit beyond the thickness steps past the
      cell and marches on (else thin foreground objects punch holes). Verify with mirror rays first.
  (b) half res 1 spp GGX VNDF (trim the grazing tail u2 *= 0.85-0.9, reject rays below the
      geometric normal); outputs (hit radiance * conf, conf) and (ray dir view, hit distance, 0 on
      miss); full res resolve: neighbors' hit points -> L, H, weight D_GGX(N, H, a) / pdf x
      bilateral depth / normal; tight 2x2 below roughness 0.08; output a hit distance for (c).
      Judge the look only after (c).
  (c) temporal: reproject the surface and the virtual image (position + dir * hit distance),
      prefer virtual on smooth planar hits or the tap closer to the 3x3 mean, variance clamp as
      gi_temporal; history invalid on resize, off, frames without SSR. Then delete the pyramid,
      ssr_blur (t22) and s10; the composite Loads one full res t21.
  Next per review: own R16 max-1/w Hi-Z pyramid (conservative at odd sizes; the AO pyramid is
  not conservative and not always there) with SSSR style cell stepping; then half res GGX VNDF
  rays + BRDF weighted spatial resolve + temporal with virtual depth reprojection.
  Stage 2a done (Hi-Z, Dec 2026): own pyramid ssr.hpp state.hiz, r32g32_float at half size (6
  mips = levels 1-6, cells 2 to 64 px), x = closest surface's 1 / w (max), y = farthest's (min),
  sky in neither (EMPTY 0 / 3e38); built from the view positions (ssr_hiz_build) and level by level
  (ssr_hiz_downsample); the last column / row folds in the third source texel at odd sizes
  (SsrHizLast), so cell min(p >> L, size_L - 1) always covers p. R32 instead of the review's R16:
  no rounding, so no bias or first cell special case (+13 MB). Level 0 is the view position
  texture itself (exact). ssr_trace walks cells: skip a cell if the ray's 1 / w over it stays
  above the closest (in front) or below the farthest surface plus its thickness (thickness grows
  monotonically with depth, so the farthest bounds all); a ray going away first advances to the
  closest plane; then finer. At a pixel the part of the ray between the surface and its thickness
  is the hit (its start); else the next pixel at level 1 (thin foreground objects: the ray passes
  behind and marches on). Replaces the linear steps, bisection and jitter. Quality = iteration cap
  48/96/160. Checked in a Python simulation against a per pixel march (random boxes on a floor,
  odd sizes, 107x45 to 860x360): no hit differs; mean 14-24 iterations, p95 40-70; with cap 64
  about 6 % of rays ran out (hence 96 on Medium); 8 levels instead of 6 did not help.
  Tom's test (3440x1440, log clean): Solution Nine 78 -> 72 fps with SSR High (before Hi-Z
  73 -> 64 at a similar spot: ~1.9 ms -> ~1.1 ms); house 85 -> 79 (~0.9 ms, unchanged: short
  rays); Low / Medium / High within 1 fps of each other (cap rarely reached). Question: GI light
  not in the reflections? Measured on his screenshots (GI on / off, SSR on): reflections of the
  fireplace and the chest get 18-50 % brighter with GI, the plain floor 6-12 %; the fireplace's
  stone itself only 1-4 % (faces away from the fire). So GI does reach the reflections (they are
  the finished previous frame); the glow GI puts on the floor itself is not mirrored by that floor
  (correct), misses fall back to the cubemap (no GI there).
  Review of the Hi-Z (Melchior, Dec 2026), applied:
  - cell stall: a ray nearly parallel to an axis crossing an edge against the minor axis landed
    exactly on the edge after s_exit, floor() kept the old cell and s_epsilon (0.01 px along the
    major axis) moved the minor coordinate by less than an ulp: tens to all 160 iterations lost.
    Now a point on an edge counts to the cell the ray enters (ceil - 1 for negative deltas) with a
    0.001 px tolerance (covers rounding either side; misassigns at most 0.001 px), no s_epsilon.
    Float32 simulation of edge crossings (3440x1440, sky only): old 739 / 3000 rays hit the cap,
    new 0 (mean 56 -> 19 iterations),
  - rays coming closer (delta_k > 0): the hit took the band's back end (confidence 0); now the
    frontmost end, a touch of the back edge alone is no hit; delta_k == 0 accepts k == k_front,
  - the advance to the closest plane is clamped to the cell (tiny delta_k),
  - both ends of the ray clipped to the screen (a start biased off screen near the borders),
  - divisions out of the loop (inv_delta, inv_delta_k, 2^-level by asfloat), the thickness only
    when the ray reaches the pixel's depth, GiIsSurface without the square root (also GI).
  Re-verified in a float32 simulation (3440x1440, random boxes, axis aligned rays of both signs,
  1200 rays, unlimited cap): no hit differs from a float64 per pixel march, no stall; mean 30
  iterations, 0.7 % of the rays would reach High's 160. Not taken: 2x2 core in the Hi-Z build
  (the build is a tiny part of the cost). Confirmed by the review: the farthest surface skip
  (monotonic thickness; closest-only Hi-Z: mean 23 -> 102 iterations behind characters), odd size
  coverage (all sizes 1..199 and up to 3840), the bind order, lifetime and resize handling.
  Tom's test of the fixes (log clean, High, 3440x1440): house 82 -> 76 fps (~1.0 ms), Solution
  Nine 80 -> 73 (~1.2 ms); reflections complete and stable.
  Hi-Z for the other effects: no.
  After 1.11.0 (Melchior's overall review, 9.0 / 10; v1.4 got 8.5): GT-VBAO's slice integral per
  run of open sectors (firstbitlow; telescoping, float32 check against the old loop over 20k masks:
  max difference 5e-7); gi_temporal clamps the history to the current 3x3 neighborhood (mean +- 2
  sigma, wide for gi_main's noise). Not taken from that review: runtime DXBC patching instead of
  the 1580 light wrappers, splitting addon.cpp, ComputeBackup in bloom / motion blur / AO (work as
  is); contact shadow strength squared on the sun not found in the code. Tom's test: GT-VBAO Ultra +3 fps at
  the same spot, GI debug view much calmer. Release 1.11.0 and its tag were deleted and redone
  with these two changes folded in (no 1.11.1); Replace Composite (Debug) moved to the Screen
  Space Reflections section, above its Debug View. AO, GI, sky occlusion and contact shadows are horizon searches
  (every sample at a fixed distance counts, nothing to skip) or short rays of a few steps.
  Stage 2 ideas: GGX sampled rays + temporal
  and spatial denoise (SSSR), half res.
  The select chain also explains
  the image difference: it blends rows with float mads, so the uint envSpaceType (1, 3) is a
  denormal and flushes to 0. Lesson for asm_to_hlsl.py output in general: a dynamically indexed
  cbuffer read must not go through asuint/asint, and indices must not pass through float registers.
- **Menu tabs** like the Endfield mod, once more features land.
- **Patch check** (idea from Lightwarden's PatchWatch, own implementation; their plugin is AGPL,
  the rest All Rights Reserved: no code): at startup / first frames record which hooked shader
  hashes were seen (composite 0x3ED01E99, sun lights, AO, fog, bloom, SSR chain, ...); after a
  game patch show in the menu (and log) which features found no shader and are inactive, instead
  of silently falling back to vanilla.
- **Per feature GPU cost** in the menu: D3D11 timestamp queries (disjoint query per frame, read a
  few frames later, no stall) around the mod's passes for AO, Sky Occlusion, GI, SSR, bloom and
  motion blur; shown as ms, averaged. Replaces fps comparisons with screenshots on/off.
- **Water reflections (planned, Dec 2026)**: water is the only place left with the game's own
  reflections. Dump analysis (dump_asm, Dec 11): the game has a separate water SSR chain.
  0x5F3C7F36 masks the water surface (depth test against Hi-Z), the trace runs as water geometry in
  0x5901A900 / 0xD6B8B50C (64 steps) or 0xC7460E51 (32 steps, lower setting): Hi-Z walk with the
  interpolated geometry normal (v2, flat, no waves), no refinement, thickness heuristic, 5% screen
  edge fade; output rgb = g_SamplerReflection color * confidence, a = confidence * fade (fog
  blended in). 0x9A2EEC52 / 0x264796FF blur it, 0x8DBE0BBF mixes sharp and blur by alpha (-0.4)
  into g_SamplerReflectionMap. The water surface shaders (852 PS with g_WaterParameter, 420 of
  them sample the reflection map; 0xC2857DD3 is one) read that map in screen space, offset by the
  wave normal (* 0.015), and fall back to the probe cubemap array (t2) where alpha is low.
  Plan A (small): replace the 3 trace shaders with the mod's Hi-Z walk (refinement, more steps,
  better thickness, same output contract), so all 420 surface variants profit untouched. Waves
  stay the game's screen offset. Plan B (big, after the Feb 2027 expansion at the earliest):
  wave-correct reflections in the surface shaders = generator over the 420 variants. Open:
  reflection RT resolution (m_BlurRenderTargetPixelSize hints at a reduced blur target, check in a
  trace). Out of scope: wave simulation, foam, caustics, refraction rework.
  Trace Dec 11 (3440x1440, game reflections on): the whole water chain runs at HALF resolution
  (1720x720): 5F3C7F36 mask (water meshes) -> 5901A900 trace (water meshes, 64 steps) ->
  9A2EEC52 / 264796FF blur, each twice (h/v) -> 8DBE0BBF mix, which shows the blur alone below
  confidence 0.4 and only reaches the sharp half res trace at full confidence. Screenshots: the
  ship reflections are faint, contourless smears; next to a hull almost nothing (misses).
  0xD6B8B50C is a fullscreen draw before the world SSR pyramid, not water. So Plan A = replace
  5901A900 (+ C7460E51) with the mod's Hi-Z walk (hits, contact) AND 8DBE0BBF (show the sharp
  result, blur only for low confidence/noise). Full resolution would need the 1720x720 targets
  and the surface shaders' screen scale (cb5[3].zw) changed: later, only if half res still looks
  soft.
  Plan A built (Dec 11, untested): water_reflection_trace.hlsli (WaterReflectionTrace_0x5901A900 /
  _0xC7460E51, hand ported; mod: 128/64 steps, step fade over the last quarter, IGN jitter from the
  pixel position, 4 step binary refinement at the start level) and WaterReflectionMix_0x8DBE0BBF
  (weight lerp(saturate(a - 0.4), saturate(2a - 0.5), Water Sharpness); alpha follows the sharp
  color). Setting Water Reflections (C++ float, on_replace) = A/B against vanilla.
  Waves (Jan 2027, `lighting/water_reflections.hpp`, slider Water Waves): the trace bends its rays by the
  wave normal. The game writes it at full resolution (world space, o0 * 2 - 1, a = 1) with 6 shaders into
  the second G-buffer, long before the trace; hair and glass follow into the same texture (the trace refuses
  normals more than 60 degrees off the mesh's; RT1 would tell them apart, these six write exactly (0, 0.3,
  0, 0) there, no other shader in the dump does: for stage 2). The module takes the render target behind the
  first water draw, t20 in the trace, null without water, let go at the tone map. A ray into the water goes up
  again (next wave). The surface shaders still shift the map by 0.015 * normal.x and take 10 % of the waves
  for the cubemap: 420 variants, only with a pack (stage 3, with the rain rings). Tested by Tom (Jan 2):
  works, water passes 0.178 -> 0.218 ms (3440x1440). From Balthasar's review: the plane test checks the
  surface that was hit, with unscaled uv, on the camera's side of the water (under water almost every hit
  was lost, also in vanilla); no steps for rays towards the camera. Not taken: RT1 (stage 2 reads the
  normals per pixel, then). Stage 2: see Full resolution below.
  Under water (trace underwater.txt, Jan 2) the game draws the whole chain too, and the surface shaders
  (0x34F82A17, 0x12601905, 0x9E84FA81) read the map. Tom saw no reflection from below, with the fix too:
  they weight it by Fresnel, seen from below the refraction seems to cover it.
  Sky (Jan 2027, `lighting/water_sky.hpp`, slider Water Sky): where a ray finds nothing, the trace adds the real
  sky with confidence 1, so the surface shaders use it in place of the cubemap. It is a cube map of 1024 per face
  (5 faces, none below) around the camera, drawn with the game's sky, star and cloud shaders behind and before the game's
  own draws, with other matrices (`water_sky_cameras` writes the cloud shaders' camera). Order in a frame:
  water G-buffer, background composite, sky, stars, clouds, trace, mix, late water (below). Stars and clouds are
  only taken from the context that drew the sky (`clouds_context`), and every background composite drops the sky of a scene that never got to its tone map (Balthasar's review). No sky under roofs and in caves: seen at the edge of the screen, else
  by the sky visibility of the ground below the water (G-buffer 3 .z, baked), fading to the horizon. The game's mask
  0x5F3C7F36 leaves out water whose reflection goes back towards the camera (a circle when looking down), the mod's
  does not. Cost: about 0.03 ms (3440x1440, before the stars and with 512 per face). Known: no moon and sun; the surface shaders' extra glow of
  sun and moon (g_AmbientExtra) goes where the reflection map has alpha; the variants with two textures are in no
  trace. In fog, blizzards and some snow the sky is one color (0xFDB2F4FC) and the water stays the game's: houses,
  the inn and the view under water draw it too, and nothing reliable tells them apart (the inn has sun light as well).
  Tested by Tom (Jan 2) by day, night, in rain, at piers and in an open cave.
  Stars (Jan 2027): three draws between sky and clouds, the field with the milky way (0xE68709DB) and two kinds of
  sprites (0x0B9870BB, 0x7DAFDD73). `water_sky_stars` writes their matrix (VS b2, turned by b0) for each face and their
  parameters (b3): the sprites twice as large as in the sky (STAR_SCALE), else they get lost in the softer reflection.
  They only show where they are brighter than the sky, which they read from the screen's sky texture: here a 64x64
  copy per face. Checked outside the game against a normal camera: median offset below half a pixel. The moon
  (0x3B62A394) is a quad the game places on the screen, seemingly only while it is in view, so its data is missing when
  you look at the water; the sun is 0xBBCB756B. Both left out.
  Late water (Jan 2027): some water, in Tulliyollal the largest part (trace tulliyolal_night.txt), is traced after the
  mix, at full resolution straight into the scene. Its surface (0x61ED3521) is drawn over that and reads the reflection
  map, where nothing was traced for it: no reflections, in vanilla too. Why the game does that is unknown. The mod draws
  it into the map behind the mix (`OnMixDrawn`, `OnTraceDraw`), only with Water Full Resolution, Water Waves or Water Sky on. So it skips blur
  and mix: Water Sharpness has no effect there, and weak hits stay sharp. With a low sharpness, late water may look
  sharper than the water beside it (to filter both together, the draws would have to come before the blur).
  Tested by Tom (Jan 2): stars, day and Tulliyollal by night.
  Full resolution (Jan 2027, `lighting/water_full_resolution.hpp`, setting Water Full Resolution, no pack): trace and mix
  are drawn into the mod's own textures, the surface shaders get the own map where the game binds its one
  (push_descriptors, from the mix to the tone map, like the AO). In place of the game's stencil mask the water is tested
  against a copy of the scene's depth. The color comes from the scene itself (the game: a half copy). The blur stays
  at half resolution and reads the full trace. The mix takes the trace itself, the game's is blurred once before: so
  Water Sharpness 0 is a bit sharper than vanilla here. The targets are set once per trace pass, the game binds
  everything anew behind it (checked in all traces). Measured by Tom (Jan 2, 3440x1440, two places): Water Reflections
  0.18 -> 0.47 and 0.27 -> 0.75 ms, the frame +0.27 and +0.49 ms. Offline with the whole picture full of water the trace
  takes 1.2 to 1.4 ms instead of 0.45. About 100 MB, made with the first water, released when switched off.
  Limit: a late trace draws into the own map, D3D11 then drops it from every slot it is bound to, and only t0 and t1 come
  back. A surface behind it that counts on an earlier bind would get no map. Not in the traces (Jan 2): 15 of 43 late
  traces come after a surface, but the map is bound to no slot then. If that changes, remember the slots set in
  OnPushDescriptors.
  Rain rings (Jan 2027, stage 3, slider Water Rain Ripples, no pack): the trace tilts the wave normal by the puddles'
  `RainRipples` at the water's world position. Bending the reflection alone is not enough: offline under a grey sky hardly
  visible, from above not at all. So the far side of a ring gets light (`RIPPLE_LIGHT` of the sky at the zenith), divided by
  the Fresnel term the surface shaders multiply the map by (all 420 variants read a table, its content is unknown:
  Schlick, at least 0.05), more than real water shows from above. Only on level water seen from above, up to
  half a wave per pixel (about 10 m at a flat angle), not under the cover map's roofs (only with puddles or snow and Dry
  Under Cover) nor where the ground below sees no sky. Strength times `puddles::state.rain`, which also runs with puddles
  off. A cover map roof counts from about a meter above the water (piers), so a character
  standing in the water has no rings right around it. Needs Water Sky (else the map's alpha is 0 between the hits). Where the
  game draws no sky (fog, blizzards) only the reflection bends, without the light: left like that. Offline at 3440x1440 with the picture full of water:
  0.1 to 0.25 ms in rain, up to 0.05 without, where the output stays the same bit for bit. Tested by Tom (Jan 2).
  Far waves (Jan 2027): the average of the wave normals is not flat. At small angles that alone moved far
  reflections off the shore or turned them over (reproduced outside the game with a constant tilt of 0.03; the
  tilt itself was not measured in the game). So the trace takes the average of 9 taps along the row out there, without
  hair and feathers (depth, 25 degrees): with them, patches of reflections appeared beside the character. Slight distortions
  are left at the tips of a mount's wings now and then, fine for Tom. The price: far
  reflections are less distorted, fine for Tom. The trace costs up to 0.1 ms more with the whole picture full of far water.
- **Watch list from the reviews** (do only once Tom sees the problem in game):
  - SSR grazing stretch (ssr_sample.hlsli, 5 taps) has no depth weights: possible bleeding of
    long streaks across object edges (Melchior and Balthasar).
  - gi_temporal validates the history by view distance only: add a normal check (packed normal in
    the gi_prepass geometry) so two surfaces at the same depth (wall / floor in a corner) don't
    share history; the 3x3 clamp already limits it (Balthasar).
- Smaller: AO stability, Godot SSCS (waits for a confirmed MIT merge).
- **Maintenance round (after the open fixes, when there is time; Tom, Dec 13)**: split addon.cpp
  (settings, shader table, hooks, presets) into modules, and make every module save and restore
  its compute state the same way (ComputeBackup everywhere instead of ao_full's SaveUavs and the
  like). No visible change; easier to keep working on. From Melchior's rating after 1.12.0
  (maintainability 7.5 / 10).
  Split done (Dec 13, 4 commits, each built and tested by Tom): addon.cpp 2665 -> 621 lines, keeps
  the composition (shader table, hooks across modules, device / swap chain / present, DllMain).
  New modules: scene_finish.hpp (sharpening, film grain, ReShade Before UI), d3d11_state_backup.hpp,
  shader_injection.hpp (the shader data instance), user_settings.hpp (setting list, values, AO
  per mode values, ApplyDerivedSettings, preset Off), presets.hpp (preset switching, Remember Last
  Preset, hotkeys), info_page.hpp, debug_views.hpp (AO / GI debug views), light_prepass.hpp
  (G-buffer capture, point light hooks); motion_blur.hpp took the motion blur inputs. Modules get
  the shader data through Use() and register their own destroy / present handlers.
  ComputeBackup everywhere (Dec 13): ao_full's SaveUavs / RestoreUavs (UAVs only, through
  ReShade) are gone; ao_full (main, temporal), sky occlusion, bloom and motion blur use
  ComputeBackup, which now also puts back the game's CS shader, constant buffers (incl. b13, where
  the mod pushes its shader data) and SRVs t0-t7. The composite's constants at CS b0/b1 are a
  separate call (BindCompositeConstants) for GI and SSR only; the passes behind game compute
  passes need the game's constants, which stay bound.
  Tested by Tom (Dec 13: all AO modes / resolutions, sky occlusion, bloom, motion blur, GI, SSR):
  no issues, clean ReShade log. Maintenance round done.

## Optimizations from the Evercold benchmark (Dec 18-19, 2026)

Profiled and measured in the Evercold benchmark mod (branch `ffxivevercold`, its HANDOVER.md has
every run and number), then ported here unchanged apart from the comments. All exact: same result
as before, verified by Melchior's review for SSR.
- Performance rows split: AO: CORTAO Main, Sky: Build / Clear + Scatter / Downsample / Horizon
  Search, SSR: Hi-Z / Trace / Resolve / Temporal / Blur (scopes in `ao_full.hpp`,
  `sky_occlusion.hpp`, `ssr.hpp`; `addon.cpp` has none of its own for these).
- Sky occlusion (Melchior's concept steps 1, 2, 5A, plus gathers): CORTAO's sky test only on the
  open rays, sky directions from a table, an azimuth polynomial instead of atan2; scatter with
  group shared reduction (one write per block), tile culling, far writes only outside the near
  map, 2x2 gathers per thread (sampler at s15); far map skipped when unused; single pass
  downsample; horizon search with fewer per step terms. Sky own rows 0.665 -> 0.30 ms.
- SSR: resolve and temporal write each output once; the temporal pass fetches the virtual image
  only where it counts; tile classification: `ssr_hiz_build` marks 8x8 tiles with a surface
  smoother than the max roughness (r8_uint, one per history pair, cleared first); trace, resolve,
  temporal, blur skip unmarked tiles and taps into them; the composite reads the mark at t22; the
  temporal pass counts history from tiles unmarked last frame as 0 with count 0. SSR 1.01 -> 0.46
  ms (light), 1.41 -> 1.14 ms (heavy). The Hi-Z build costs about 0.04-0.05 ms more for it (the
  extra G-buffer 1 read; neither gathering the stores nor reordering the loads changed that).
- Not kept: a group shared SSR blur (slower in heavy scenes than the texture cache).
- `ao_full::PushViews` holds 16 views (the SSR passes bind 9; with 8 the 9th corrupted the stack
  and crashed at the first SSR frame).
- To check here (no clean mirrors in the benchmark): reflections on mirrors, water edges, wet
  floors, rough floors, tile borders (no 8x8 grid), camera pans (no stale patches), the SSR debug
  views; sky occlusion under roofs and trees, with a short and a long range.
- Melchior's port review (Dec 19): clean, the shaders byte-identical to Evercold. Applied: the
  cascade atlas must be a multiple of 16 texels wide (the scatter's groups), far map UAV unbound
  when unused, `t8` unbound after the resolve, comment fixes. In-game Clear + Scatter is higher
  than in the benchmark mostly through BetterShadows (4096 atlas): 0.18 -> 0.59 ms (Tom, Dec 19).
- Not possible with fxc (cs_5_0): returning early from the scatter for culled tiles and blocks of
  1 and 2 before the reduction's group syncs (Melchior's finding 3). fxc rejects any group sync
  after such a return (X4026), also when the path is decided by one thread and shared through
  group shared memory with syncs around it. Tried on branch `ffxiv-scatteropt` (Dec 19), dropped.

## Auto Thickness for GT-VBAO (Dec 21, 2026, phase 1a, done: an option)

Concept by Melchior after Musa's MGSV mod (mqhaji/renodx@4b9fd8b, `gtvbgi.cs_5_0.hlsl`, MIT) and
the Shadertoys of bjornornorn (3clGWB) and TinyTexel (dual CC0 / MIT); own implementation in
`ao_full_main.cs_5_0.hlsl`, credited in its header. `AOThicknessMode` (`CUSTOM_AO_THICKNESS_MODE`,
0 Auto, 1 Fixed, default Fixed while in testing). The shader lives in `ao_full_main.hlsli`, built
twice: `ao_full_main` (Fixed, identical to the old shader apart from comments) and
`ao_full_main_auto` (`AO_AUTO_THICKNESS`), picked by `MainPipeline()`. `AOThickness` shows only in
Fixed. Auto walks both sides of each slice outwards together (the steps outer, so the occluder
state carries from step to step, one fetch per side per step; at least one pixel per step):
- depth from the mip texel center, its position along the slice from that center too;
- a new occluder after the sky (z >= 65000) or the screen edge, or where a step is steeper than
  about 26 degrees to the view ray (scaled with the thickness scale) and doesn't continue the
  slope of 1 / z of the two steps before (affine in screen space on a plane). The slope test
  allows 25 % plus the snapping error (offset off the slice / step length, both steps, capped at
  0.25 each): without it 10-20 % of the steps on floors at a grazing angle started an occluder in
  a Python simulation (2560x1440, 60 degree fov, floor and wall planes), with it 1-3 %;
- thickness = (half the gap before the occluder's first sample + distance to its first sample) x
  a per slice side scale exp2(1.4u - 0.7) (antithetic between the sides), capped at
  min(2 x radius, 4 m); the back pushed along the sample's own view ray, and at least as far back
  as the occluder start's back;
- consecutive samples of one occluder are joined (front of the previous sample);
- isotropic distance falloff (no material thin compensation in Auto); the back and the angles are
  only computed for samples that pass it.
First version (one runtime-branched shader, the sides one after the other, one fetch chain per
side): Tom (3440x1440, GT-VBAO Full) AO 2.13 ms Fixed, 5.28 ms Auto, frame 14.1 -> 17.3 ms; looked
very good, debug views fine. Hence the separate pipeline, both sides per step and the late angles.
Second version (per side state in arrays indexed by the unrolled side loop): Auto 6.8 ms, Fixed
2.03 ms, worse than the first; most likely fxc kept the arrays in indexable temporaries (memory).
Third version: the state of each side in its own struct (`AutoSide`), the step in a function
(`AutoStep`) called once per side, so everything stays in registers: Auto 4.33 ms, Fixed 2.03 ms
(3440x1440). Fourth version: smaller state per side (flags in one uint, 1 / z from the previous
point, the start's view ray only where needed, side sign and thickness scale as arguments) for
fewer registers: Auto 4.43 ms, Fixed 2.14 ms (with Sky Occlusion running again), the same +2.3 ms.
So not register bound; the cost is the work per sample (about twice the fixed path's math).
Tom's decision: Auto stays as a second option (looks very good, debug views fine), Fixed the
default. Not tried (would change the look slightly, maybe 0.5-0.8 ms): the back only from the
sample itself (not also from the occluder start), the occluder start test every second step.
Debug views: `AODebug` is a list: Off, AO, Bent Normals. Raw AO (main pass output without denoiser),
Auto Thickness, Occluder Starts and Material IDs were development views, removed on Dec 29, 2026
(they also showed up with CORTAO, where they made no sense); the code is in git up to `394b3652`.
Next phases: 1b GI (`GI_THICKNESS`, done), 1c the half res path (`AO_0xB88AE7DF`): skipped by
Tom's decision (Half is rarely used; Auto would need a runtime branch there and the game's prefilter
mips), 2 foliage: first the check whether foliage has a material category of its own (then
AO debug view "Material IDs", `idx >> 5` of the G-buffer's w, in both main pass variants, Full only).

### Foliage (phase 2, Dec 21, 2026, done)

Tom's check with the Material IDs view (Gridania and other areas): category 7 is exactly grass and
bushes, tree trunks and leaves share the ground's category, characters and monsters are 1. So in
Thickness Mode Auto (0) the prepass writes a foliage flag (category 7) instead of the thin
compensation into the pyramid's y (Auto has no thin compensation), and the downsample keeps it by
weighted majority (the depth weights, so it doesn't bleed onto walls behind). `ao_full_main_auto`
reads it per sample: foliage bits go into `leaf_once` / `leaf_more` instead of `occluded`, the
slice gets `MaskIntegral(~solid) - 0.5 x MaskIntegral(once & ~solid) - 0.25 x MaskIntegral(more &
~solid)` (half the light behind one foliage occluder, a quarter behind more; Musa's weights).
Mode 2 "Auto, Solid Foliage" (same pipeline, `foliage_enabled` false, the prepass writes thin as
in Fixed) for the A/B comparison. Fixed: prepass, downsample and main pass behave as before.
Tom: looks great, most visible on bushes.

### Melchior's review of phases 1a, 1b and 2 (Dec 21, 2026, done)

- Foliage: consecutive samples of one bush overlap, so `leaf_more |= leaf_once & bits` made most
  single bushes two layers (25 % light). Now `AutoSide.leaves` collects an occluder's foliage bits
  and `AutoFlushLeaves` counts them as one layer when the side's next occluder starts (and after
  the step loop). Solid bits go into `occluded` per side, so foliage on the other side in the same
  step can't clear them any more.
- GI Auto: `fresh` used the whole front .. back range including the start's back extension, so the
  last sample of an occluder lit sectors hidden behind its start. Now `lit_bits` (front to its own
  back, joined) gates the light, `bits` (with the start's back) still occludes.
- AO Auto cost: multiply by the gap instead of dividing by 1 / gap, 1 / z of the previous sample
  and 1 / length of the start kept in `AutoSide`, the thickness only after the falloff test.
  Same result. Not taken from the review: the back pushed by
  thickness x 1/z (depth instead of along the ray, a slightly different look) and `t * t` for
  `pow(t, cConstant0[1].z)` (a game constant whose value we don't know, and Fixed does it too).
  Before: Auto ~4.4 vs Fixed ~2.1 ms at 3440x1440 (ratio 2.1). Tom's measurement after the trims
  (another scene, medians): Fixed 1.21 ms, Auto 2.32 ms (ratio 1.9), GI 1.21 ms in both, frame
  14.59 vs 15.73 ms. Looks fine in game.

### Noise comparison (Jan 2, 2027)

Checked whether EA's FAST noise (github.com/electronicarts/fastnoise, BSD-3-Clause, not MIT; the texture of the
Falcom mod, 128x128x32 with two uniform values) would improve the mod's effects: no, not taken. Offline, idealized
march jitter and cone samples through a simple TAA: the interleaved gradient noise (IGN) and R2 formulas we use leave
less error than the texture; its advantage is that the rest has hardly any regular pattern. Then the real AO passes
(main, denoise, temporal) on a synthetic scene, some of the game's constants guessed, without bent normals, sky
occlusion and DLSS:
- CORTAO: its hash stays. IGN + R2 flickers more and leaves fine streaks, Hilbert + R2 and FAST are only a few
  percent better.
- GT-VBAO Auto: the thickness noise used R3's third constant 0.43016, which is 1 - 0.56984, so it only mirrored the
  step noise and left bands that never averaged out. Now sqrt(2) - 1: error after all filters on Low 0.0103 -> 0.0044
  still, 0.0132 -> 0.0095 in motion, flicker on Low 0.0046 -> 0.0057. Tom: looks good. Never pair 0.56984 with 0.43016.

## Auto Thickness for the GI (Dec 21, 2026, phase 1b, done: an option)

`GIThicknessMode` (0 Auto, 1 Fixed, default Auto since it measured +0.07 ms, Advanced) binds a C++ float (`gi::thickness_mode`)
that picks the main pass pipeline (`gi::MainPipeline()`), so no shader data field was needed (none
left: `ShaderInjectData` is exactly 128 floats). `gi_main.hlsli` is built twice: `gi_main` (Fixed,
the old shader apart from comments, `GI_THICKNESS` 0.5 m) and `gi_main_auto` (`GI_AUTO_THICKNESS`).
Auto is the GT-VBAO logic (see "Auto Thickness for GT-VBAO") on the GI's half res view positions:
the side loop stays outer (sequential, each side its own state in plain variables), the position
along / off the slice comes from the rounded texel offset, a non-surface texel separates
occluders, meters per texel from radius / radius_texels scaled by the depth ratio, cap
min(radius, 4 m), thickness scale from its own noise (R2 with swapped axes). The sine weight and
the facing test keep using the sample's own front. No debug view of its own (the GI result goes
through the temporal and spatial filters; the occluder logic is the one checked in the AO views).
Tom (3440x1440, CORTAO, GI Medium): GI 1.170 ms Fixed, 1.238 ms Auto (+0.07 ms); looks good.

## Sky Occlusion with BetterShadows (Dec 21, 2026)

The port review (5a4f879f) made the cascade atlas check require a width that is a multiple of 16
(the scatter's 16x16 texel groups must not straddle two cascades). BetterShadows' "higher shadow
map resolution" gives an atlas that fails it, so no cascade was captured and Sky Occlusion stayed
off (no "camera constants" line in the log, Sky rows 0). Now the scatter lays its groups out per
cascade (ceil(width / 16) rows of groups per cascade, `SV_GroupID`, partial last row and column),
so any even width works; the hpp dispatches cascades x ceil(width / 16) x 16 rows. A depth only
target that is taller than wide but rejected is logged once per size
("... is no cascade atlas ...").

## Fast Rough Rays (Dec 20-21, 2026, an option, default off)

Melchior's remaining SSR ideas from the Evercold review, which change rough reflections slightly
(`SSRFastRoughRays`, `CUSTOM_SSR_FAST_ROUGH`): for rough rays (pdf > 0) the search limit falls to
half and the range from 200 to 80 m between roughness 0.15 and the max roughness (the length fade
follows); rough hits read the scene color with one trilinear SampleLevel (sampler at CS s15)
instead of two manual bilinear fetches. Tom (Solution Nine): SSR Trace 0.671 -> 0.586 ms (0.676 -> 0.506 with the cell hits), hardly
visible up close, distant rough reflections fade earlier, so an option rather than the default.
Dropped: hits on Hi-Z level 1 cells from roughness 0.25 (a wall in Solution Nine flickered in the
History debug view: the hit pixel within the 2x2 cell followed the ray noise); a branchless DDA
loop (an axis with zero delta needs its branch anyway).

## Review by Balthasar (Astra, Dec 19, 2026), verified against the code

Read-only review of `e0acc424`. Verified and fixed (package A):
- GT-VBAO `SectorMask` (mod and `AO_0xB88AE7DF`): an empty interval beyond the horizon saturated
  both ends to 1 and still set sector 31; now returns 0 when `t1 <= t0`.
- GI composite: with no fitting tap the closest one was used unweighted (a thin railing before a
  lit wall took the wall's bounce light); now faded out with its relative depth difference (full
  up to 10 %, none from 30 %). Changes the look on thin foreground objects slightly. Melchior
  (Dec 21): the fade has to cover the weighted sum too, which normalized tiny weights back to full
  up to about 28 % and then dropped to 11 %; it does now.
- Performance timers: `custom_shaders.at()` at attach threw for a hash missing from the table (a
  game patch); now logged and skipped.
- Composite copy: only replaces the draw when its probes were bound (`CompositeReady`), and the
  probe copy honours the D3D11.1 constant range of b2.
- Fog: a failed scene copy binds null at t20 (the point lights can leave G-buffer 1 there).
Verified, not fixed (Tom uses no Dalamud windows outside the game): a second swapchain on the
game's device (Dalamud multi-viewport windows) shares and destroys the scRGB final pass
resources (`DeviceData`) and its presents reset the frame histories (scene copy, positions, AO,
GI, SSR). Fix if a user reports it: a game swapchain owner check in the frame callbacks, the final
pass resources per swapchain.
Low priority / not fixed: SSR debug views land in next frame's scene copy (only while a debug
view is on); full AO targets kept when switching to half res (~105 MB at 3440x1440); far map kept
allocated below 120 m (21 MB). Speculative, no trigger found: depth 0 as a surface in the CORTAO
prepass (the game clears to 1), foreign command lists in the sky capture, AO output vector vs.
loader thread destruction, D3D11.1 offsets in the cascade capture, same-value tile mark stores.

## Review of the shader packs by Balthasar (Dec 29, 2026), verified against the code

Read-only review of `b1163923..9615588d`: no blocker, the 5,569 pack shaders read exactly the 15
listed fields. Fixed (both packs stay byte-identical):
- The ABI list could miss a field behind a macro defined twice, token pasting or a struct parameter
  while `--check` said OK. The builders now check the compiled shaders (`CheckInjectionReads`).
- A `shaders_index.csv` older than the dump hid new lights and materials from the builders, and the
  AO list still matched. `FindCandidates` now reads every pixel shader the CSV lacks (the CSV stays
  only because reading all 30,000 files can take over 100 s).
- `index_shaders.py` gave 647 lights (and nearly all materials) no role since they moved to the
  packs; it reads the packs' hashes now.
- The loader refuses pack version 0, which the builder never writes.
Not changed: the header (ABI, type) isn't covered by the CRC, only the payload. One flipped bit in
those 4 bytes and nowhere else isn't realistic; include the header at the next format change.
The add-on can't know that a pack predates a game patch (ABI rule above). `ld` / `gather4` reads of
the AO aren't recognized, but `asm_to_hlsl.py` fails on them, which stops the build; check
`SamplesOcclusion` when it learns new opcodes.

## Second review of the shader packs and the folders by Balthasar (Dec 29, 2026), verified

Read-only review of `9615588d..50b41b03`: no blocker, all include targets the same as before the move.
Fixed (scripts only, both packs stay byte-identical):
- `generate_from_asm.py` with a wrong folder deleted all 115 iris and mask shaders and emptied their
  tables without an error (older than the move). It now checks everything before writing.
- `compare_hashes.py` didn't know the shaders in the packs, so it missed lights and materials that
  disappear with a patch. It counts them per family now.
- `FindCandidates` trusted CSV rows of a broken or empty `.asm`. Rows without bindings or instruction
  count are read from the `.cso` now, a hash indexed twice is an error.
- Three pack shaders listed as "known" in SHADERS.md weren't reported when missing; being in a pack
  counts as replaced now.
Not changed: `CheckInjectionReads` also counts swizzle components an instruction doesn't use. That can
only refuse a correct shader, never accept a wrong one, and no pack shader is affected.

## Hue Shift and PsychoV (Dec 2026)

Feedback after 1.9.0: Solution Nine neon nearly white with PsychoV, fine with RenoDRT. Cause,
checked numerically in OKLab: since the 1.8.0 Hue Shift fix the shifted color has the vanilla
saturation (chroma per lightness of the clip; e.g. HDR (3, 0.3, 6): chroma 0.49 -> 0.26, i.e.
vanilla pink (1, 0.3, 1) scaled up), before it kept the full HDR chroma. RenoDRT keeps that
saturation; PsychoV (cone response) desaturates bright colors towards its peak, so the now
vanilla level pink went towards white. Fix in the tone map: after PsychoV the saturation of the
shifted color is restored (only up, never beyond it), weighted by Hue Shift strength x how far
the game clips the color (saturate(max channel - 1)); then scaled under the peak if the strongest
channel exceeds it. Unclipped colors keep PsychoV's look. Test screenshots (Solution Nine pillars)
showed PsychoV also turning the bright purple cores towards blue (hue ~229 deg vs 250-277 with
None / RenoDRT), so the hue of the shifted color is restored the same way.

Hue Shift v3 (same day, after HDR screenshot measurements, 16 bit PQ PNGs decoded to nits): the
saturation restore above only covered partly clipped colors; pillar cores that vanilla clips to
plain white got no hue at all and PsychoV turned them blue (266-272 deg vs 290 with RenoDRT). The
original RenoDX FFXIV mod (Ersh) corrects only the hue after DICE towards Uncharted 2 per channel
of the untonemapped color. Adopted: hue_reference = renodx::tonemap::uncharted2::BT709(hdr) before
the tone mapper, renodx::color::correct::Hue(mapped, reference, CUSTOM_HUE_SHIFT) after it, for
every tone mapper; the clip based pre tone map shift and the PsychoV restore are gone. Measured on
the HDR input: stripes 273 deg -> U2 287 (clip 295), pillar core 294 -> 312 (clip 327), hair
55 -> 68 (clip 108), face 51 -> 64 (clip 106).


Hue Shift v4 brightness (Dec 15, 2026, after 1.13.0): Tom measured Solution Nine's right neon
tube at peak 10000 (JXL HDR screenshots, 200 brightest pixels): None Y 906 nits (blue channel
8973), PsychoV Hue Shift 0 Y 1649, Hue Shift 100 Y 7062, plain white. Cause: the rule "strongest
channel stays the tone mapper's" (from the RenoDRT 240 nit case) turns a purple light white at its
blue channel's level. Now: OKLab lightness of the tone mapper times (1 + k s_mapped) / (1 + k
s_shifted), s = chroma / lightness (a Helmholtz-Kohlrausch stand in, k = Hue Shift Brightness,
default 1), capped at the tone mapper's strongest channel and the peak. Tom also wanted pink
instead of white cores: the clip reference is taken from the light scaled to at most Hue Shift
White (default 16) times over the clip, so only its strongest channels clip (purple -> pink).
Both are test sliders; numpy estimate on the tube (PsychoV HS0 as mapped): white 16 -> about
(2700, 990, 4070) nits BT.2020, Y 1620; white 100 / k 1 -> Y about 3100. To check at peak 1000 /
1500 and with RenoDRT (the 240 nit case).
Tom tested (Dec 15): looks good. Both sliders stay in Advanced; Hue Shift White default 80 (close
to vanilla, users can lower it for pinker cores), Hue Shift Brightness 100.
Hue Shift Mode (Dec 15, Tom's idea: the post tone map shift makes the tone mappers look alike in
highlights): 1 = Before Tone Map, hue only. OKLab ab of the input blended towards the clip's ab at
the input's lightness (a white clip pulls no hue), then rescaled to the input's chroma; lightness
unchanged; no post shift then. Earlier pre tone map attempts (1.8/1.9 clip shift incl. saturation:
PsychoV paled it again to near white; v3 Uncharted 2 hue: too blue) differed: saturation was moved
too, or the reference had no hue at white cores (Hue Shift White now gives one). A/B test pending.
Result (Dec 16, Tom's screenshots, tube top 300 px): PsychoV Before 729 nits rose-white with a
yellow streak at the tube edge (the near-white clip's slight yellow flips the blended hue);
RenoDRT 569 / Prism 586 flat saturated magenta (hue only keeps full chroma, and neither tone
mapper pales to white by itself). Fixing needs saturation again = the 1.8/1.9 double paling.
Removed; After Tone Map stays (Hue Shift White covers the pinker look).

## PsychoV39 (Dec 30, 2026)

`src/shaders/tonemap/psychov/psychov39.hlsl` is ShortFuse's file unchanged (from Discord, not in
RenoDX's repo yet). `ApplyPsychoV` (common.hlsli) adapts it. It replaced PsychoV35 after Tom's test in
game (Dec 30, 2026); the version with both and a switch is commit a6fd1b17.
Numbers (numpy port, checked against the real file compiled as C++ through a small HLSL shim; peak
1000, game 200):
- Neutral: grays identical to 35, luminance of colors within about 2%, highlight saturation differs a
  little.
- Its hue clip replaces our post tone map Hue Shift. Hue in OKLab, SDR clip / 35 without Hue Shift /
  39: neon (3, 0.3, 6) 327 / 312 / 328, fire (6, 2.2, 0.35) 108 / 67 / 108, luminance within 1%.
  In BT.709; its default AP1 turns blue 266 -> 294. Only the hue moves, not the saturation as in
  ours, so PsychoV has no Hue Shift White and Brightness (RenoDRT and Prism do). A core SDR clips to white stays tinted.
- Blended in with the same `clip_amount` as before: always on, colors SDR doesn't clip shifted by 3
  deg on average (8 at p95); with it 0.2, and the ramp around the clip follows SDR within 1-2 deg.
  Clip point = the game's 1, before Exposure.
- The hue clip runs in ApplyPsychoV, before Saturation, with 39's own turned off (Balthasar's review):
  after Saturation above 50 (or Contrast below 50) negative BT.709 channels grew in it until its
  luminance match exploded, (0, 0.376, 4) -> (0, 0.377, 4) at Saturation 100 went from 0.54 to 4.85.
  At 50 the same result as 39's own (1e-4). Fading it out for negative channels also worked but lost
  the neon hue (Saturation 80: 313 instead of 330 deg).
- Strong blue (0.1, 0.2, 4) gets 263 deg, SDR 269: 39's soft clip, not our call. Left as it is.
- No saturation control of its own: ApplyPsychoV scales the input around its Yf (as 35 did).
  Limited to 95% of the way to a zero cone: exactly at zero rounding decided the color.
- Sliders 0-2, 1 = neutral: highlights 2^(2(h-1))-1, shadows 2^(1-s)-1 (its positive values darken),
  midtones 2^(m-1)-1. 35's Highlights 0 flattened everything bright to mid gray, 39 doesn't.
- New shared.h fields come after the ones the packs read: no ABI change.
Compiled with fxc (Dec 30, 2026): no errors or new warnings in these files. The compiled shader gives the
numbers above (WARP and GPU), and no invalid colors in 72 slider combinations with 200,000 random colors.

## Prism 1.0 and tone mapper values per type (Dec 17, 2026)
- tonemap/prism.hlsl = Jon's Prism 1.0 (tool repo reference/prism.hlsl, MIT header; only the
  include paths changed for its folder). Config changes: gamut_compression_mode became
  output_gamut_mode (a clip, Off / BT.709 / P3 / BT.2020), new input_gamut_mode (conditioning
  before the inset, default BT.709) and gamut_expansion_guard. 1.0 no longer ships High
  Integration: its matrices moved to common.hlsli next to PRISM_FFXIV_*. PRISM_DEFAULT_* is now
  1.0's (BT.709 target, high attenuation, filmic hue flight).
- ToneMapValues per tone mapper (user_settings.hpp, like AO / Bloom): psychov_values (old keys of
  Highlights / Shadows / Contrast / Saturation), renodrt_values (old keys of Highlight Saturation,
  Blowout, Flare, White Clip; ...RenoDRT for the four others), prism_values (Prism... keys, Jon's
  units). ApplyDerivedSettings copies the selected type's into the shared tone_map_* fields (the
  shaders didn't change). Prism-only controls bind straight to custom_prism_* fields (shared.h, 10
  new + 2 padding = 128 floats). Output Gamut 0 = Auto resolved in ApplyDerivedSettings.
- MigrateToneMapKeys (DllMain, before settings::Use): per preset, a missing new key is filled from
  the old shared one (Prism converted: 50-scale * 0.02, blowout * 0.01, Deep Shadow slider =
  (flare * 0.02)^(1/5)); tested on a fake ini, a second run changes nothing.
- Deep Shadow's slider is the tool's (0-1, value^5), like deepShadowV2 in authoring.js.
- Also per tone mapper (Tom, Dec 17): LUT Strength, Black Floor Offset, Hue Shift, Hue Shift White,
  Hue Shift Brightness (ToneMapValues, ToneMapperValueSetting: same units for all three, PsychoV
  the old keys, "...RenoDRT" / "...Prism" for the others; migrated the same way, per key, so it
  still runs for presets migrated by the first build).
- Grading import (prism_custom.hpp ReadGrading): Copy HLSL's comment lines (authoring.js
  updateHlsl: "// Prism grading: k=v, ...", "// contrast function=pow", "// Peak=..., compression=,
  white clip="). Button "Apply the tool's grading" while the text has them; UpdateSettings, the
  custom setting's on_draw returns true so the menu saves the preset. Peak ignored, white clip
  clamped to 1-100. Tested with the tool's exact format (14 values, Deep Shadow 0.24 round trip).
- Prism no longer hidden in Simple mode (HidePrismInSimpleMode / menu::before/after_page_draw
  removed).
- Tested in game by Tom (Dec 17): looks good.
- Melchior's review 8 (Prism part, checked by Claude), fixed: migration clamps to the new
  sliders' ranges and skips non-finite values (Flare > 50 gave Deep Shadow > 1, a negative one
  NaN, which the load clamp doesn't catch); Tone Mapper and the grading button apply at once
  (on_change_value / on_change, before: one frame with the previous tone mapper's values); the
  import clamps every value to its setting's range (FindSetting), allows spaces around '=' and
  '+', rejects "1.2abc" / "powered", reads pow / anchored in any case, is parsed once per edit
  (Slot::grading) and only offered for a valid paste; White Clip (RenoDRT) and Prism Primaries
  through ToneMapTypeSetting / PrismSetting; tooltip example 1000 / 203 = 4.9.

## Prism tone mapper (Dec 2026)

- Jon (author of several RenoDX mods, Dragon's Dogma 2 among them) shared `prism.hlsl` on the
  RenoDX Discord for FFXIV and offered to tune new primaries from screenshots of problems.
- Kept byte for byte in `tonemap/prism.hlsl`, so a new version from Jon just replaces the file.
- License: MIT, confirmed by Jon in the mod's Discord (Dec 13, 2026); he will add the header to the
  file himself. Credits (README, menu) say "Prism tone mapper by Jon (MIT)". He also posted a second
  primary set tuned for a BT.709 tone mapped game (inset / inset to XYZ / outset matrices, can be
  passed to CreateResolved without touching his file) and his tool
  https://oopydoopy.github.io/Prism-Primary-Tool/ ; Tom tests the default primaries first.
  Its includes use `../../../shaders/...`, which resolves from `src/games/ffxiv/tonemap/` (not from
  the mod folder itself, despite the comment in the file).
- FFXIV primaries (Dec 13): Prism's default primaries (BT.2020 inset, made for games that tone map
  in BT.709) kept Solution Nine's neon purple. Tom tuned in Jon's tool on a scene EXR: neutral
  primaries in BT.2020 (inset = BT.709 -> BT.2020, outset its inverse, inset to XYZ = BT.2020 ->
  XYZ). `PRISM_FFXIV_*` in common.hlsli, passed to CreateResolved (Jon's file untouched). Note: the
  tool's "Download RenoDX HLSL" does not include edited primaries, only "Copy HLSL" shows them.
- Tone Mapper option 4 (`TONE_MAP_TYPE_PRISM`), `ApplyPrism` in common.hlsli: default primaries
  (Prism Default, BT.2020 D65), anchor 0.18 -> 0.18, peak = PeakRatio(), Reinhard C-infinity
  shoulder. Exposure multiplies the input; Highlights, Shadows, Contrast, Saturation, Highlight
  Saturation, Blowout, Flare (-> deep_shadow) and RenoDRT's White Clip slider map onto the config
  (all 1 = neutral, like Prism's own defaults). Gamut compression Display P3 in HDR, BT.709 when
  Windows HDR is off. Hue Shift runs after it like for the other tone mappers.
- Untested in game so far; compile-checked with slangc only.

## Scene EXR capture (Dec 2026)
- `scene_capture.hpp`, button "Save Scene EXR" (Prism Custom 1 / 2, next to "Open Prism Tool"). Sets
  `custom_scene_capture`; Tonemap_0x85E777EF then writes `DecodeGame(encoded)` (the tone mappers'
  input: after the game's exposure, tint LUT and motion blur, before RENODX exposure, Hue Shift and
  the LUT bridge) instead of its output for one draw. OnToneMapDrawn copies the bound RTV
  (RGBA16F, cropped to the viewport for DLSS/FSR render sizes) to a staging texture, maps it and
  writes an uncompressed half float B/G/R OpenEXR with BT.709/D65 chromaticities (own writer, no
  library) to the game folder: FINAL_FANTASY_XIV_<date>_scene.exr. The next frame shows the raw
  image once. Purpose: tuning Prism primaries in Jon's web tool on real FFXIV scenes.

## SSR reprojection check (Dec 13, 2026)
- Tom: in motion (TAA off too) reflections lit up: the tree's reflection showed the bright wall
  behind it. ssr_trace takes a hit's color from last frame's scene color at the hit reprojected
  with m_ViewToViewPrevMatrix / m_ProjectionMatrixPrev, without checking what was there.
- ssr.hpp copies this frame's view positions (mip 0, same format, CopyPreviousPositions behind the
  trace) as previous_positions; valid next frame only if copied (OnPresent). ssr_trace (t6) compares
  last frame's view position at the reprojected pixel with the hit in last frame's view space
  (GiReprojectionError, ssr_common.hlsli: distance difference / (0.05 + 0.02 d)); > 1 = no hit.
- Debug View is now Off / Reflection / Reprojection (2): the check for every surface pixel
  itself (green same surface, red another, yellow off screen, blue no last frame); the 5 tap
  stretch is skipped in that mode. Purpose: see whether whole areas turn red while the camera
  moves (previous matrices out of step with the scene copy) or only object edges (disocclusion).
- Not yet: the GI reads last frame's color the same way (gi_prepass), noise hides it there.

## SSR stage 2 (Dec 13, 2026): concept by Melchior, reviewed by Claude
- Concept (Melchior): half res GGX VNDF rays (2x2 pixel rotating per frame) -> full res spatial
  resolve (3x3 half res, BRDF / pdf, bilateral plane / normal / roughness, compressed average) ->
  temporal (ping-pong history, surface + virtual image reprojection, previous_positions check,
  variance clamp in compressed space, sample count) -> remove pyramid, blur level, stretch.
- Review changes: his SsrHalfOffset bit formula gave (0,0) (1,1) (1,1) (0,1), (1,0) never: a lookup
  table (SSR_HALF_OFFSETS). traced_surface keeps normal + roughness, the resolve loads the
  neighbor's exact view position at its traced pixel instead of a reconstructed depth. Near mirrors
  (< 0.08) use the same 3x3 with a distance weight exp2(-d^2) to the traced pixel instead of a
  separate 2x2 window. The Reprojection debug view moved into the resolve (full res). Virtual image
  point for the temporal: position * (1 + hit distance / |position|) (his correction of the
  handover's "position + dir * distance", which is the hit itself) - confirmed.
- Step 1 done (untested): ssr_trace half res (SsrLoadSurface, SsrSampleVndf, outputs color / ray /
  surface), ssr_resolve.cs_5_0.hlsl (t0 view positions, t1-t3 traced, t4 previous positions, t5-t7
  G-buffers 0/1/4; u0 resolved), ssr_sample.hlsli one Load at t21; pyramid, blur level,
  ssr_downsample and the 5 tap stretch removed already (composite.hpp still binds t22 null and the
  s10 sampler: step 3). Debug View: Off / Reflection / Reprojection / Raw Trace.
- Step 1 tested: no flicker, stair lines gone, but colored dots on rough floors that Raw Trace did
  not show (Tom's check): the resolve's weight D / pdf (cap 8) is 4 N.V / G1 for an unchanged
  direction, well below 1 at grazing angles, while a tail sample whose parallax corrected direction
  lands near this pixel's lobe center hit the cap: one hit outweighed its 8 neighbors many times.
  Now the pdf ratio pdf_here(l) / pdf_neighbor(l) (SsrVndfPdf; 1 for an unchanged direction), cap
  SSR_MAX_PDF_RATIO 2.
- Step 2 done (untested): the resolve also writes resolved_surface (u1: oct normal, roughness, -1
  none, mean hit distance). ssr_temporal.cs_5_0.hlsl (t0 view positions, t1 resolved, t2
  resolved_surface, t3/t4 history color / count, t5 previous positions; u0/u1 the other pair):
  surface reprojection (GiReprojectionError per tap) and virtual image (plane check per tap),
  blended by roughness (virtual weight 1 - 2r), bilinear by hand with per tap rejection instead of
  a sampler (no CS sampler, ComputeBackup unchanged), clamp to mean +- 1.25..2.5 sigma of 3x3 taps
  2 px apart in compressed space, count up to 4 (mirror) .. 16 (roughness 0.3+). The history is
  bound only with previous_valid (same passes write both). Debug 4 Resolved, 5 History (instead of
  "Temporal Weight": red none, green surface, blue virtual; writes count 0, so leaving it starts the
  history over).
- Step 2 tested: better, but grain stayed even standing still (Raw Trace / Resolved / History
  screenshots Dec 13 12:38). Cause: the clamp's taps 2 px apart see the same rays (the resolve
  spreads each over ~6x6 px), so mean +- k sigma sat on this frame's noise and the history followed
  it. Now taps 4 px apart, window 3..5 sigma while the reprojection moved < 1.5 px (1.25..2.5 in
  motion), rough surfaces up to 24 frames.
- Tested again (Dec 13 12:49, Raw / Resolved / History / Reflection): better, rough surfaces no
  longer look like mirrors, but still restless; stage 1 (blurred pyramid) was calmer. The
  Reflection view showed 4-6 px blocks on the half res grid: glossy neighbors had no distance
  weight, so a 2x2 block read the same rays with the same weights every frame and the grid stayed
  visible even averaged. Now glossy weights also exp2(-d^2 / 8) to the traced pixel, and a final
  ssr_blur.cs_5_0.hlsl (t0 view positions, t1 temporal output, t2 resolved_surface; u0 blurred,
  read by the composite): 5x5 bilateral, tap spacing 1 px at roughness 0.05 to 3 px at 0.4, mirrors
  untouched, the history stays unblurred (SSSR's order: resolve, temporal, blur).
- Still restless (Dec 13 13:00), colored pixels flying in Resolved. Melchior's review (checked by
  Claude, all taken except where noted):
  1. SsrCompress / SsrExpand by the brightest channel (SsrPeak) instead of the luma: blue 64 stayed
     11.4 compressed, saturated neon passed resolve, clamp and blur nearly undamped. Correct.
  2. Trace noise on the half res texel (id.xy; traced_pixel's step 2 folded R2 into 2 columns) and
     IGN's frame shift on the position (as gi_main). Correct.
  3. Blur: two 3x3 passes (ssr_blur.hlsli, ssr_blur_a / _b), compressed, second spaced 1..3 by
     roughness: gapless (the single 5x5 at spacing 3 read a grid and copied bright pixels into dots),
     18 taps instead of 25. Pass A writes into resolved (free after the temporal). Mirrors and
     pixels without reflection pass through linear and are skipped as taps. Correct.
  4. Rough hits read the scene color over 4 diagonal neighbors (1 px from roughness 0.15, 2 px from
     0.28) in the sqrt encoding, cap 64 -> 16 by roughness. Changed: the hit pixel itself counts
     too (weight 0.2 each); his 4 diagonals alone could miss a 1 to 2 px neon tube the ray hit.
  5. Temporal neighborhood skips taps without reflection (their 0 pulled mean down, sigma up). Taken
     now; his static clamp of the current value (now within previous +- 0.35) only if still needed.
- Tested Dec 13 13:20: no flying pixels, much calmer. Some noise left on rougher surfaces, so:
  scene_color gets 5 mips (CheckFormatSupport MIP_AUTOGEN, GENERATE_MIPS + render target bind,
  CopySubresourceRegion into mip 0, GenerateMips while SSR is on; single level otherwise). Rough
  hits read the mip of their cone share (half angle ~2 alpha, diameter 4 alpha * distance in
  pixels at the hit depth, 1/16 of it: about 9 x 24 rays gather per pixel), trilinear with a
  hand made bilinear (SsrRadiance); replaces the 4 diagonal taps. Mirror rays (pdf -1) read mip 0
  as before. Temporal: with motion < 0.5 px and count >= 7 (rough only, mirrors stop at 4) the
  current frame is limited to the history +- 0.35 compressed (Melchior's prio 5).
- Tested Dec 13 13:33: clearly better, accepted by Tom. Stage 2 done.
- Step 3 done: composite.hpp binds only t21 (ssr::CompositeView, one view; t22 and the s10
  sampler of the old pyramid are gone), SSR_MIPS removed, README SSR section updated.
- GI reprojection check (Dec 13): last frame's view positions moved out of ssr.hpp into
  previous_positions.hpp (copied in addon.cpp's OnBackgroundCompositeDraw behind the SSR and GI
  passes, once per frame, while either is on; valid if copied last frame). The check is
  GiReprojectionError in gi_common.hlsli now (was SsrReprojectionError; older notes above use the
  new name). gi_prepass binds them at t3 and takes no light where last frame saw another surface.
  SSR keeps its own history validity (history_written / history_valid), since the positions can
  now be valid while SSR was off (GI on).
- Melchior's second review (Dec 13, checked by Claude):
  1. Stale mips: with GI on and SSR off the copy skips GenerateMips; switching SSR on, the first
     trace read mips of another place or uninitialized memory (NaN could stick in the history).
     scene_color::EnsureMips (mips_valid, reset at each copy) runs at the copy while SSR is on and
     in ssr's OnBackgroundCompositeDraw before the trace. Mips only from 16 px (5 levels) and with
     RENDER_TARGET support too. Taken.
  2. SSR_CONE_SHARE 1/32 instead of 1/16 (sharper, less sqrt mip darkening on roughness 0.08-0.2):
     not taken for now. The lod only prefilters a fraction of the lobe's own blur (at roughness 0.1
     the reflection is ~70 px blurry, mip 2 = 4 px), and 216 rays x (1/16)^2 just about cover the
     cone, 1/32 leaves gaps (more noise). Worth an A/B if neon on medium glossy floors looks dull.
  3. SsrRadiance scales by the mip's actual size (1080p: mip 4 is 67 high, not 67.5). Taken.
  4. GenerateMips state, typeless + GENERATE_MIPS, CopySubresourceRegion into mip 0, copy order,
     history validity, Prio 5b side effects, GI "no light" on rejection: all confirmed fine.
  5. Three outdated comments (resolve luma, ssr_sample source, trace previous positions). Fixed.

## Release 1.12.0 (Dec 13, 2026)
- SSR stage 2, water reflections, Prism, Save Scene EXR, GI reprojection check, Hue Shift fixes.
- Prism is experimental and only offered in Advanced mode: the Tone Mapper setting's is_visible
  resizes its labels to 4 (no Prism) in Simple mode unless Prism is selected (so the label for the
  selected value exists and it can be switched away). Needs Hue Shift 100 until Jon's primaries for
  FFXIV are in.
- Known issue in the notes: Tjoma's motion blur at the right side / thin line bottom left (goes away
  with Motion Blur off); not reproduced by Tom yet. Suspect: viewport / DLSS render region clamp
  in the motion blur sampling.

## Prism primaries test (Dec 13, 2026)
- Setting Prism Primaries (Prism only): BT.2020 (neutral, default), High Integration (Jon's
  suggestion; his file is identical to prism.hlsl's PRISM_HIGH_INTEGRATION_*), Prism Default.
  Tom: none is right; BT.2020 comes closest but is still a bit too purple. Waiting for Jon.
- Dec 14: fourth option Custom (stays even once FFXIV primaries are found, so users can tune their
  own). Menu: button that opens https://oopydoopy.github.io/Prism-Primary-Tool/ and a multiline
  field for the text of its Copy HLSL button. user_settings::ReadPrismCustomText takes the 9
  numbers in the braces after `PRISM_INSET =`, `PRISM_INSET_TO_XYZ =`, `PRISM_OUTSET =` (grading
  comment lines ignored, the mod's sliders do that); on error the last valid matrices stay. Global:
  saved as three ini keys PrismCustomInset/InsetToXyz/Outset with 9 numbers separated by spaces
  (the ini can't keep line breaks, commas split values), LoadPrismCustom at start rebuilds the
  field text from them. Shader data: 27 floats (PRISM_CUSTOM_MATRIX_FIELDS, contiguous, copied by
  memcpy) + custom_prism_custom_valid; without a valid paste Custom runs the BT.2020 matrices.

Prism Custom moved to prism_custom.hpp (Dec 16, 2026) with two slots (Prism Primaries 3 = Custom 1,
4 = Custom 2, for A/B). Custom 1 keeps the ini keys PrismCustomInset/InsetToXyz/Outset, Custom 2
uses PrismCustom2*. Each slot keeps its own text, values and status; Apply() (every frame from
ApplyDerivedSettings) copies the active slot into the one set of 27 shader floats and sets
custom_prism_custom_valid; the shader takes it for primaries >= 3.
(Prism 1.1.1 update: Custom 1/2 now store the 3-matrix attenuation triplet under
PrismCustomInsetLow/Mid/High and PrismCustom2InsetLow/Mid/High; legacy PrismCustomInset /
PrismCustom2Inset keys migrate automatically when no modern key is present.)

Motion blur split v2 (Dec 16, 2026, Red on Discord: Object only smears the own character): the
blur vector was camera * Camera + (velocity - camera) * Object. A followed character has screen
velocity ~0, so its object part was -camera: smeared by the camera's motion. Now each pixel keeps
its own velocity and only the strength is chosen: Camera where velocity == camera reprojection
(static world), Object where they differ (faded over 0.25..1 px per frame of difference). The
followed character stays sharp, limbs / weapons / NPCs blur by their real screen motion.

## Melchior's review 6 (Dec 17, 2026, 3754adca..994c762b; checked by Claude)

All points checked against the code; fixed:
1. Update check read loop: a failing `WinHttpQueryDataAvailable` left a partial body that could
   end as kDone; now it counts as failed. Chunks are clamped to the 8 MB cap.
2. Pre-releases were counted (GitHub lists them unauthenticated): skipped now via the release's
   own `"prerelease"` key (it follows `tag_name`, before the release text). per_page 50 -> 100.
3. `ParseVersion` took "-0" (from_chars on int); every part must start with a digit now.
4. `asked` / `enabled` atomic (no reliance on present and overlay sharing a thread); `Start` does
   a plain load before the CAS; Retry button after a failed check.
5. Info button: room for the circle is reserved in the button width, so it can't cover the label
   in narrow windows.
6. Motion blur: the 0.25..1 px camera/object split is measured per 1/60 s (frame time scaled), so
   slow NPCs at 240 fps still count as objects; without the camera texture the blur takes the
   stronger slider instead of 100 %.
7. index_shaders.py: StructuredBuffer / tbuffer blocks no longer count as cbuffer (struct, array,
   variables); multi-dim arrays and `} name;` struct members are read. Found while checking: the
   variable regex also needed `\s*` before `// Offset:` (long declarations have no space there).
8. parse_trace.py: UTF-8 output, Ctrl+Z at the prompt takes the number, "-" alone is no name,
   NFC normalization.
Not changed: add-on reload while the request is in flight (the module reference delays the unload;
the window is under a second normally, and ReShade has no in-game add-on reload), Git Bash
isatty (Tom uses PowerShell).

## Melchior's review 5 (Dec 16, 2026, 1884dc06..bc57b4ca; checked by Claude)
Fixed (all checked against the code):
1. Auto Exposure: the history was undone with the *current* setting; a switch 100 -> 0 % in a dark
   scene took vanilla's 3.0 as damped, 3^100 = inf, exposure spiked to max. Now
   custom_eye_adaptation_previous (set behind each adaptation draw, addon.cpp
   OnEyeAdaptationDrawn; 1 at start) undoes it, and the result is clamped to [min, max] (also
   covers a changed min). float32 sim (rate 0.03, exposure 3, 100 -> 0 -> 50 -> 100 %): no spike,
   no drift, 0 -> 100 snaps back (was a slow ramp). Melchior's steady state sim: drift < 0.03 %.
2. Pupils: each ring copy keeps the setting it was made with; the undone value is bounded
   [1, 10] and finite (min 1.0 assumed; a zone with a higher min gives wide pupils at low Auto
   Exposure, not inf). Ring reset when the feature is off; a copy is read once only.
3. PrismPrimaries had no on_change_value: one frame with the previous slot's matrices.
4. Hue Shift: brightness factor only for OKLab L > 1e-5 (L <= 0 flipped sign or divided by 0);
   cap = the tone mapper's strongest channel without PeakRatio (wide gamut BT.709 channels may
   lie above the peak: discontinuity at clip_amount > 0); strongest > 0 guard.
5. Prism Custom: IsInvertible (finite determinant) in ReadText and Load; text terminated after
   Load; ActiveSlot by lround and bounds; braces per CXX_STYLE; shared.h comments.
Not taken: a direct <deps/imgui/imgui.h> include in user_settings / prism_custom. settings.hpp
defines ImTextureID before including imgui.h, a direct include first would break that. Removed
unused includes from user_settings.hpp (array, cmath, string, reshade, gi, ssr).

## Melchior's review 4 (Dec 14, 2026, before 1.13.0, 2b20799f..842beaae; checked by Claude)
Glare, bloom per type and the cbuffer packing came out clean. Fixed (all checked against the code):
1. Custom Prism parser took nan/inf/1e999 as valid (strtof): now std::from_chars + isfinite, and
   bounded by an end pointer (no reliance on the terminator), locale independent; the ini numbers
   are written with std::to_chars.
2. ParsePrismMatrix could take a "<name> =" from a comment or OLD_<name> and jump to the next
   matrix's brace, or give up at a first bad place: now left word boundary, no "//" before it on
   its line, only spaces between '=' and '{', and a bad place is skipped (continue).
3. get_config_value gets size - 1 (terminator stays). Empty field / errors say whether the last
   valid primaries stay. Each pasted matrix must be invertible (|det| >= 1e-6). static_assert that
   the 27 floats are contiguous (memcpy).
4. bloom::OnBrightPassDrawn checks state.device; streak textures are freed when Glare is left;
   direct includes in bloom.hpp; two stale "linear light" comments.
Not changed: custom_pass_* reset only at the end (glare_combine doesn't read them); trailing
characters after the 9 ini numbers (only hand edits).

## Melchior's review 3 (Dec 13, 2026, after the addon.cpp split; checked by Claude)
1. Real bug, fixed: the tone mapper's is_visible shrank its labels to 4 in Simple mode, also in
   the menu's header pass, and they stayed shrunk; Setting::ReadFromConfig limits values to
   labels.size() - 1, so loading a preset with Prism (hotkey, preset buttons, Remember Last Preset
   after a switch) gave RenoDRT, saved on the next change. Now menu::before_page_draw /
   after_page_draw (user_settings::HidePrismInSimpleMode / RestorePrismLabel) shrink them only
   around the page's settings draw (use_presets is false there, nothing loads).
2. Fixed: a failed SetupReShadePasses destroyed all passes (sharpening / grain gone, scratch
   recreated every frame); now DestroyReShadePasses only, effects off for that frame.
3. Fixed: scene_finish's passes remember their device; DestroyPasses ignores other devices.
4. Fixed: Reset All calls ApplyDerivedSettings (ResetSettings skips the change callbacks).
5. Fixed: direct includes (Windows.h, cstdint, embed/shaders.h) in the new headers.
6. Taken: menu::Configure checks the header pass before the setting's own is_visible.
7. Not taken: LoadSetting is deprecated but works; left as is.

## Bloom Convolution (Dec 17, 2026): Melchior's way A v2, reviewed by Claude
- FxBloomMode 3 "Convolution" (bloom.hpp, bloom_fft*.hlsl): Glare's pyramid (upsample_glare
  weights) plus stars convolved by FFT, added in the last upsample (bloom_upsample_convolution)
  with energy 18 * Glare, the same as Glare's streaks (3 axes * 1 / (1 - a) * (1 - a) * 6).
- Grid 1024 x 512 (shared.h), the bright pass resampled into the 768 x 384 middle (4 taps,
  StarSource weighting shared with bloom_streak). Forward DIF (rows / 1024, columns / 512), inverse
  DIT, no bit reversal: verified against numpy (1D and 2D, error ~1e-13). R, G in RGBA32F, B in
  RG32F, ping-pong; kernel spectrum RGBA32F (real, divided per channel by its frequency 0 value in
  the column pass: each channel's kernel sums to 1, neutral white); stars RGBA16F. 36 MB, only in
  this mode. Kernel rebuilt when the bright pass size or Glare Length changes (3 passes).
- Kernel (bloom_fft_kernel), in bright pass texels (CUSTOM_PASS_0/1 = texels per grid texel, so
  round at any aspect and like Glare at any resolution): Glare's 3 axes (15/75/135 deg), its decay
  (-1 / log GlareAttenuation), antialiased gaussian lines ~0.6 grid texels wide, + 0.02 per texel;
  corona ring r 14, w 4.5, 10 % of the energy; channel scale 0.92 / 1 / 1.09 (red further).
  Each part divided by its analytic integral (checked numerically: 0.90 / 0.10 within 1 %, down to
  0.86 at 200 % in 1080p where the window cuts; the frequency-0 division evens that out).
- Changes to Melchior's v2 (checked numerically before building):
  1. His corona (weight 0.03) took 51-75 % of the kernel's energy and the rays 18-44 %, moving
     2.4x with Glare Length: per part normalization with fixed shares instead.
  2. His total normalization gave the stars about 1/18 of Glare's energy at the same slider.
  3. Wrap-around reach is the whole zero border (256 across, 128 up/down), not one side's
     padding: window 200-248 / 96-124 grid texels instead of 88-124 / 44-62.
  4. Rays as gaussian lines along Glare's axes instead of pow(|cos 3 theta|, 48) wedges point
     sampled per texel (dotted near the source), and Glare's decay instead of 12 / 26 / 52 with
     1 / (r + 1.5). No core term (the pyramid has one), no atan2.
  5. ao_full::Dispatch already takes a group size (1 for one group per row / column): no extra
     helper. No separate normalize pass (the column pass divides by the frequency 0 value).
  6. The last pass reuses bloom_upsample.hlsli (tent + stars, alpha from the tent like Glare);
     its sample is clamped to the window's texel centers (the border may hold wrapped light).
- Tested in game (Dec 17): Gridania at night and Solution Nine, Auto Exposure 100 and 0. Mean
  brightness around a Gridania lantern identical to Glare (15.2 / 15.2 nits): the energy holds.
  Convolution reads softer; the corona hardly shows on large lights (kCoronaShare, kRayWidening
  are the knobs if wanted).
- Melchior's review 7 (checked by Claude), fixed:
  1. The kernel was divided by N too: its frequency 0 value scales with 1 / (bright pass texels
     per grid texel)^2 and fell under the 1e-6 guard above 4K (5120 x 2160: 8.1e-7). Only the
     image is divided by N now (the kernel's value is 0.14-2.3).
  2. Vanilla / preset Off returned before freeing anything: the 36 MB stayed. DestroyTextures there.
  3. The spatial kernel went through the RGBA16F stars texture, mostly as FP16 subnormals: it now
     uses spectrum_rg[1] (RGBA32F, free during the build).
  4. t20 / t21 cleared after the kernel build (debug layer warning for the UAV bind next).
  5. parse_trace.py: Ctrl+Z with the number's name taken looped forever; now the first free
     "<number>_<n>". update_check: "prerelease" only within the release and only as a key.

## Bloom Glare (Dec 13, 2026): Melchior's way B, reviewed by Claude
- FxBloomMode 2 "Glare" (bloom.hpp, bloom_*.hlsl): same pyramid, but level 0 decodes the bright
  pass to linear (bloom_downsample_linear: Gather per channel and square per texel, the taps sit
  on texel corners; cap 256), upsample with explicit level weights (bloom_upsample_glare,
  CUSTOM_PASS_0 = level; narrow {.42,.25,.14,.09,.06,.04} / wide {.22,.20,.18,.16,.13,.11} by
  radius, as scatter = coarser / (this + coarser)), streaks on down mip 0 (430x180 at 3440x1440;
  the concept said mip 1, which is 215x90): bloom_streak, 3 axes 15/75/135 deg x 3 stages (tap
  distance 1/4/16, attenuation^distance, both directions per dispatch, threshold 1.5 linear in the
  first stage, the last stage adds (+ + -) / 2 to the sum of the axes), bloom_glare_combine: tent
  of up 0 + streaks * (1 - attenuation) / 3 * 1.5 * Bloom Glare, sqrt for the merge.
- Per pass parameters: shader data custom_pass_0..3, set before each dispatch (Dispatch pushes the
  whole shader data), reset to 0 after the bloom passes. No extra constant buffer.
- Known by design: linear light makes thin bright lights much brighter than Pyramid (sqrt of a
  linear blur, ~sqrt(N) for a light spread over N texels). Strength to be tuned in game.
- Way A (FFT convolution) later as a fourth mode; its kernel reach is limited by the padding
  (~120 of 768 texels), so the wide veil should come from this linear pyramid.
- First test (Tom, Dec 13 21:20, Solution Nine and Gridania): far too bright, the glow washed over
  the whole screen (neon walls), Bloom Glare showed no rays (only a faint round halo; streaks on
  430x180 were wide and weak, scale (1 - a) / 3 * 1.5). Changed: the glow stays in the sqrt
  encoding (no linear decode of the pyramid, downsample_linear removed), level weights narrowed
  (three coarsest 12 / 20 / 28 % at radius 0 / 100 / 200 instead of 19-40 %), streaks at the
  bright pass resolution (860x360) from the bright pass decoded in stage 0, attenuation 0.93-0.965,
  combine sqrt(glow^2 + streaks * (1 - a) * 4 * Bloom Glare).
- Second test (21:35): Glare 0 vs 100 identical (mean difference 0.006), Glare = Pyramid at the
  defaults, radius weak. The bright pass values are small (sqrt(scene) * scene.a * masks): the
  hard streak threshold 1.5 (linear) removed everything. Now a soft one: light^2 / (light + 0.5).
  Weights: coarsest three 7 / 21 / 35 % (radius 0 / 100 / 200), about Pyramid's 6 / 17 / 34 %.
- Third test (21:44): rays now, but far too strong, visible even at Bloom Glare 1 % in Gridania
  (big stars at the lamps); Solution Nine's bright pass is much darker. Linear streaks scaled with
  the square of the bright pass. Now streaks in the sqrt encoding: source c * light / (light + 0.5)
  (light = c^2), added to the glow in sqrt space, scale (1 - a) * 6 * Bloom Glare.
- Fourth test (Dec 14 08:03, Gridania inn, forest, Solution Nine): "much better", rays a bit too
  long. Attenuation 0.93-0.965 -> 0.90-0.945 (1 / e after 10-18 instead of 14-28 texels; the
  (1 - a) scale keeps their energy, shorter rays get a bit brighter near the source).
- Dec 14 08:17: "much better". Glare Length slider (custom_bloom_glare_length from the last
  padding float; attenuation 0.86 / 0.9225 / 0.96 at 0 / 100 / 200 %, 100 % = the tested value
  at radius 100), Radius no longer sets the ray length. Bloom settings per type like the AO modes
  (user_settings.hpp BloomModeValues, BloomModeSetting): Vanilla keeps the old keys, Pyramid's end
  in "Pyramid", Glare's in "Glare"; Glare's own sliders FxBloomGlareStrength / FxBloomGlareLength
  (FxBloomGlare was renamed: "FxBloom" + "Glare" would have collided). ApplyDerivedSettings copies
  the active type's values into the shader data.

## Review of the rain puddles by Balthasar (Dec 30, 2026), verified

Read-only review of `e2a3f7ad`, 9 findings. Fixed:
1. Water pass with the constants of another pass: copies of b0 and b1 (6 of 11 traced frames had other values).
2. Ground and water writes depended on the thread order: candidate map with an atomic minimum; water with
   compare-exchange and once per cell and frame. Two runs of the test program now give the same ground map
   and puddles.
3. `puddles_flatness` read cells other threads were writing: split into `puddles_measure` and the plane fit.
4. Flatness of another floor: the mask checks the ground's height (numbers above).
5. Presents of other devices and windows: `OnPresent` checks the device, own frame counter and time, the
   water pass and the debug view no longer depend on `ran_this_frame`.
7. Cover maps: both checked, the tile map cleared after creation.
8. Zero normal in G-buffer 4: `HasReflectionNormal` (`core/reflection_normal.hlsli`), shared with the SSR.

Partly:
- 6, stale G-buffer views: dropped when the new ones can't be made and after a loading screen. No comparison
  with the velocity pass' own G-buffer, it only binds one we don't draw to; at most one frame.
- 9, frame rate: the water follows time. The ground's average stays per measurement: its height is static,
  what shows is the flatness, which follows time, and smaller steps would stall in the 0.5 mm height steps.

Re-review of `b1a72d82`, 3 findings. Fixed: a cell that changes to another floor drops the old floor's
flatness (new candidate, or the measurement itself moving by more than 1 m); the copy of the constants checks
the bound range. Found while testing that: undersides (a bridge from below) got into the ground map and
some cells swapped floors every frame, `IsUnderside` keeps them out. Accepted: the water's frame stamp repeats after 15 frames.
