# Changelog – RenoDX Final Fantasy XIV Evercold Benchmark

## Unreleased

### Changed
- **Sky Occlusion is cheaper, same look** (Melchior's concept, steps 1, 2 and 5A): the scatter of
  the shadow cascades uses the whole GPU (block maxima in group shared memory instead of one thread
  per block), skips far map writes nobody reads and tiles outside the maps; the height map mips are
  built in one pass per map; CORTAO's sky test and the horizon search do less math per pixel.
  Measured: about 0.23 ms less per frame in the benchmark, 0.5 ms in character creation.
- Sky Occlusion's scatter reads the shadow cascades four texels at a time (gathers), a quarter of
  the threads.
- Performance page: Screen Space Reflections split into its passes (Hi-Z, Trace, Resolve,
  Temporal, Blur).
- Screen Space Reflections: the resolve and temporal passes write each pixel once, and the
  temporal pass skips the mirror history fetch on rough surfaces, where it wasn't used.
- Screen Space Reflections: 8x8 tiles without a reflective surface are skipped by the trace,
  resolve, temporal and blur passes (marked while building the Hi-Z, read by the composite).

### Added
- Up to date with the FFXIV mod (ffxiv-modernize, Dec 17, 2026), with everything new there:
  **Performance page** (GPU time of every mod pass, CSV recording for benchmark runs), Bloom Types
  Glare and Convolution, Prism tone mapper, Auto Exposure, Hue Shift White, SSR stage 2 (half res
  rays, temporal, roughness blur), Object Motion Blur fixes, Save Scene EXR, update check (opt-in,
  for this mod's own releases) and the reorganized menu.
- Also from the FFXIV mod: **Prism 1.0** with its own grading controls (Jon's units, Apply the
  tool's grading), each tone mapper keeps its own grading values (incl. LUT Strength, Black Floor
  Offset and Hue Shift; your current values carry over once), and the Performance page fixes from
  reviews 8 and 9 (keeps measuring, point lights as spans, no extra work on the light draws).
- Performance page fixes from the FFXIV mod's 1.15.0: it no longer gets stuck on "Measuring..."
  (recordings with 0 frames) when the driver reports a frame done before its timings; only the
  game window's frames count (not Dalamud windows); the page shows why it is still waiting.

## 1.0.0

### Added
- First version: a port of the FFXIV mod (ffxiv-modernize, with Water Reflections and Water
  Sharpness) to the Evercold benchmark, with every feature in it. Tone mapping, color grading,
  output, bloom, motion blur, the AO modes, sky occlusion, water reflections, sharpening, film grain,
  ReShade Before UI and the letterbox removal use the game's shaders, which are unchanged.
- Ported again for the benchmark's shaders: the background composite (`0x82A522E3`, used by Global
  Illumination and Screen Space Reflections), both fog shaders (`0xD636BE93`, `0xE2DE11FC`), the 8
  sun shaders (now generated from the disassembly), every light, AO mask and iris shader
  (regenerated), and the game's SSR chain (`0xB4575E95`).
- `shader_types.hpp`: the benchmark binds the material table (`g_ShaderTypeParameter`) as a
  constant buffer; the mod's shaders read a copy of it as a structured buffer (t30).
- Tested in character creation and all benchmark scenes with every feature on (SSR only in its
  debug view).
