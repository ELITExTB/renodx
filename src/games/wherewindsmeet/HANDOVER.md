# Where Winds Meet mod: handover notes

Technical state of the `wherewindsmeet` branch (fork `ELITExTB/renodx`, based on upstream `main`) for
whoever picks the work up next, human or AI. Read this, `CHANGELOG.md` and the repo's `AGENTS.md`
files first.

State: first version (tone mapping, brightness controls), not yet tested in game.

## Workflow

- **Build:** Windows with dxc (Shader Model 6.0, HLSL 2021: no vector conditions in `?:`, use
  `select()`). Build only the `renodx-wherewindsmeet` target.
- **Shader dumps:** the DevKit dumps the game's shaders as `ps_6_0`/`cs_6_0`. The replacements here are
  those dumps with small marked edits (`// RenoDX`, vanilla lines commented out next to them).
- **Testing:** in game with the RenoDX DevKit. Its **Trace** writes every draw/dispatch of a frame
  (shader hashes, bound resources, render targets) to `reshade.log`. The game records its command lists
  on many threads: the trace is interleaved, follow one thread id for the order within a pass chain.
  It shows no resource formats.
- **Commits:** `[mod:wwm] Summary` titles; the CHANGELOG gets an entry under `## Unreleased`.
- **Licenses:** everything must stay MIT compatible. Ideas from other projects are reimplemented and
  credited. No code from GPL/AGPL or non-commercial projects.

## Render pipeline facts (Dec 2026 trace, HDR on, 3440x1440)

- The game creates an SDR swap chain (R8G8B8A8) and switches to R10G10B10A2 + HDR10 (ST.2084) when HDR
  is on. It encodes PQ itself in the output pass; the mod uses no swap chain proxy.
- One root signature for everything (12 params: root CBVs b0-b5, root constants b6, bindless style
  descriptor tables). Because of the b6 root constants the addon needs
  `allow_multiple_push_constants = true`, otherwise RenoDX skips the injection ("Pipeline layout already
  has push constants") and the shaders read an unbound cbuffer: sliders do nothing.
- Engine: NetEase's own, but the post chain is clearly modeled on UE4 (combined LUT in PQ,
  `EyeAdaptationTex`, AP1 grading with Shadows/Midtones/Highlights, Jimenez GTAO).

### Tone mapping and output

| Hash | Pass | Vanilla | Mod |
|---|---|---|---|
| `0xBB93DFE8` | LUT builder (cs, 32^3) | PQ in (1.0 = 172 nits) -> AP1 grade -> per channel toe below 1.0 (`(0.735x)(1.84485x+0.03) / ((0.630358x+1.02)(0.735x)+0.165)`, linear above) -> `cBrightnessAdjVal` gamma 0.8-1.2 below 1.0 -> AP1 to BT.2020 -> PQ x172 nits -> BT.2390 EETF (knee `1.5 Lmax - 0.5`, `Lmax = min(cHDRWhitePoint, 0.99)`) per channel -> store PQ / 1.05 | EETF removed |
| `0x739DD567` | LUT builder, SDR (sRGB out) | | not replaced (HDR only) |
| `0x99D89203` | tone map | (scene + bloom) x eye adaptation x 0.0172 x vignette -> PQ -> LUT -> PQ decode x 58.14 (1.0 = 172 nits), dither | `ApplyToneMap` after the LUT |
| `0x9D1E88A3` | tone map, fixed exposure | same with `cExposureCompensation` | same |
| `0xBC56B50B` | output, RCAS + denoise | RCAS, Narkowicz ACES then a rational inverse (round trip), x172 nits, UI gamma 2.4 x 203 x clamp(`cHDRHUDBrightness`, 0.5, 2), PQ (`cOutputColorSpace` 0) or scRGB (1) | `ComposeOutput` |
| `0x39EEABAB` | output, RCAS | same | same |
| `0xA18C1332` | output, no RCAS | same | same |
| `0x2A66734A` | output, no RCAS, point sampled, two targets | same | same |
| `0xB2E76E34` | HDR screenshot SDR copy | reads the PQ output, /172, ACES or Reinhard, sRGB | not replaced |

- The LUT builder runs only when settings change (not in a frame trace). Its replacement must be loaded
  at that moment, so the roll-off lives in the tone map pass (per pixel, follows the sliders live) and
  the LUT only holds the graded signal. Vanilla's EETF is reimplemented there (`ApplyVanillaEETF`), at
  Peak Brightness: the tone map pass's cbuffer declares `cHDRWhitePoint` too, but the game doesn't fill
  it for that pass (unused by vanilla), reading it gave a peak flickering between ~900 and ~9500 nits.
- The output pass's round trip is nearly neutral but its inverse falls short below about 3 nits
  (0.01 -> 0.006, 0.001 -> 0.0004): extra black crush. Only the Vanilla type keeps it.
- After the tone map pass: FSR (luminance pyramid `0xB9A8B311`, exposure `0x4980EC75`) or DLSS work on
  the tone mapped linear signal; the output pass reads the upscaled image.
- Measured from the user's JXL screenshots (PQ): HDR on peak about 990 nits (game peak setting 1000),
  median luminance 22.4 nits in HDR and SDR alike, UI about 203 nits.

### Units

- After the LUT: BT.2020, 1.0 = vanilla white (172 nits), unclamped above 1.0.
- `ApplyToneMap` returns BT.2020 relative to the output's scene white: 172 nits for Vanilla, Game
  Brightness for the other types. The mod treats vanilla white as paper white, so 172 nits Game
  Brightness gives the vanilla mid tones.
- PsychoV gets extended BT.709 (its transport space) with peak ratio = Peak / Game Brightness and the
  BT.2020 target (`gamut_compression_mode` 1), as in the FFXIV mod. NaN from negative cones falls back
  to a clamp.

### Hue Shift (PsychoV)

- Sunset test (Dec 2026, HDR screenshots decoded to nits): the untonemapped sun core is deep red-orange
  (RGB ratio 1 : 0.09 : 0, ~10800 nits with None). Vanilla's per channel EETF turns it yellow
  (1 : 0.76 : 0.15), PsychoV keeps the hue and pales it towards white (1 : 0.43 : 0.27, pink).
- Hue Shift blends PsychoV's OKLab a/b towards the Vanilla+ color (a/b scaled by PsychoV's lightness
  over Vanilla+'s), weighted by the slider x how far the strongest input channel goes into the
  vanilla roll-off (PQ: 0 at the knee `1.5 peak - 0.5`, 1 at peak). Then clamped to BT.2020 >= 0 and
  the strongest channel scaled under the peak. Same shape as the FFXIV mod's Hue Shift (v4), with the
  exact vanilla roll-off as reference instead of a clip.

## Ambient occlusion

- `0x697A4878` (ps, full resolution): the game's GTAO after Jimenez (fastAcos `0.15658`, cosine weighted
  horizon integration), 2 slices x 4 steps per side (16 depth taps), blue noise + golden ratio jitter
  (`cGoldenRatioNoise`), thickness heuristic (`cThinkness`), `cSkinAOScatter`. Inputs:
  `tDepthBufferLinear` (x `CameraInfo.y` = view depth, > 0.999999 = sky), `tDepthBufferDeviceZ` (HiZ),
  `tNormalAndID` (world normal, material id in `.w`: ids 7/17/4/18/14/2 spheremap encoded, 9
  reconstructed from depth), `tBlueNoise2D`; cbuffer `cWorldToView`, `cClipToView`, `cRadius`,
  `cRTAndHZUVScale`. Output: one channel visibility + `_260` (AO offset for skin and some materials).
  Its view space G = (x, -y, z), +z forward; normals forced towards the camera (`z = -|z|`).
- Radius: GTAO fades occluders out at `distance^2 * 300 cRadius.y / (10 cRadius.x)^2 = 1`, so the mod's
  CORTAO radius is `10 cRadius.x / sqrt(300 cRadius.y)` x AO Radius.
- CORTAO (`ao_cortao.hlsli`, headers in `cortao/` from the FFXIV mod, v1.0.3 with its slang fix) runs
  inside that pixel shader: no prepass (each sample reads full resolution depth and normal and packs
  them like CORTAO's prepass, mip levels ignored), no occluder lookup table (analytic ray test),
  16 samples x 16 rays. C = (G.x, G.y, -G.z); unproject = (2 cClipToView.x, -2 cClipToView.y,
  -cClipToView.x, cClipToView.y). Result: `saturate(pow(visibility, AO Strength) + _260)`.
- Noise (Dec 2026 test, debug view screenshots): with CORTAO's white noise hash the mask was clearly
  grainier than the game's GTAO under FSR 4 (XeSS resolved it better). CORTAO's sample rotation and
  radius dither now come from the game's blue noise + golden ratio sequence (`CORTAO_RANDOM_OVERRIDE`,
  the only change to the vendored `CORTAOMainPass.h` besides the FFXIV slang fix).
- Consumer `0x1A72068F` (ambient pass): `pow(AO, SHAOParam.w)`, `min` with the GI AO (`tGIAO.w`),
  applied to the SH / GI ambient term only; its output is added to the light buffer by `0x1CE1F0A0`
  (blend state unknown). The AO Debug View returns the raw mask x 4 from there (alpha 1), so direct
  light and fog are still added on top. Other consumer variants not in the trace: `0x68D436B4`,
  `0xA597F2F3`, `0xE8BDA349` (no debug view there).
- Possible next steps: the prepass (packed depth/normal mips, cache friendly, as in CORTAO's design)
  needs own resources and a dispatch from the addon; the occluder lookup table needs a bound texture
  (or a static array); bent normals need a format upgrade of the AO target and the consumers; a clean
  debug view needs the AO target bound in the output pass (addon side).

## Open list

- Test in game: all four tone mappers, LUT rebuild after a settings change, the four output variants,
  scRGB output (`cOutputColorSpace` 1, if the game offers it).
- Check that the tone map pass's render target is a float format (vanilla writes values up to 58, so
  it should be).
- Compare Vanilla+ (172 nits) with Vanilla: only the black crush (and the HUD brightness) may differ.
- Test CORTAO: performance (full resolution, 16 x 16), noise with TAA/DLSS/FSR, whether the debug view
  shows the mask cleanly or the light buffer blend adds it (then do the debug view addon side).
