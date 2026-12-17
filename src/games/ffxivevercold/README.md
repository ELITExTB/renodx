# RenoDX for the Final Fantasy XIV Evercold Benchmark

A port of the [FFXIV mod](../ffxiv/README.md) to the official *FINAL FANTASY XIV: Evercold
Benchmark* (DirectX 11). The benchmark runs a newer build of the game than the live 7.x client, and
several shaders differ, so the mod needs its own addon. Everything is set in the ReShade overlay,
on the RenoDX tab.

## Installation

1. Install [ReShade](https://reshade.me) **with full add-on support** for
   `game\ffxiv_dx11.exe` in the benchmark folder.
2. Download `renodx-ffxivevercold.addon64` from the
   [releases](https://github.com/ELITExTB/renodx/releases) and put it next to that `ffxiv_dx11.exe`.
3. Turn on HDR in Windows (on an SDR display the mod runs at fixed 80 nits).
4. In the benchmark's graphics settings, turn on **ambient occlusion**: the mod's AO, sky
   occlusion and motion blur take their inputs from the game's AO passes.
5. Open the ReShade overlay (Home key) and go to the RenoDX tab.

## Features

All settings of the FFXIV mod; see its [README](../ffxiv/README.md) for what each one does.

| Feature | In the benchmark |
|---|---|
| Tone mapping (incl. Prism), color grading, Hue Shift, output (scRGB / HDR10) | same shaders as the game |
| Vignette, Sharpening, Film Grain, ReShade Before UI, Remove Cutscene Letterbox | same shaders as the game |
| Bloom (Vanilla, Pyramid, Glare, Convolution), Motion Blur, Auto Exposure | same shaders as the game |
| Ambient occlusion (GT-VBAO, CORTAO, Vanilla Full), Sky Occlusion | same AO shaders; the AO masks are regenerated |
| Fog Strength, Fog Hue Preservation | ported again: both fog shaders changed |
| Lighting (Experimental): diffuse BRDF, contact shadows | ported again: the sun shaders and every light shader are regenerated |
| Global Illumination, Screen Space Reflections | ported again: new background composite |
| Water Reflections | same shaders as the game |
| Reactive Pupils | ported again: the iris shaders are regenerated |
| Performance page, Save Scene EXR, update check | same as the game (the update check looks for this mod's releases) |

Settings are stored in the benchmark's own ReShade configuration, apart from the game's.

## Measuring performance

The benchmark is a fixed, repeatable run, so it suits comparisons. Open the **Performance** page,
press *Start recording*, close the menu and run the benchmark; press *Stop recording* at the end.
The page then shows the average GPU time of every mod pass over the run, and the CSV next to the
add-on has every frame (time, GPU frame time, one column per pass) for a closer look per scene.

## Verification

Build the `ffxivevercold` target (Windows, fxc, Shader Model 5.0), then check in the benchmark:

- Tone Mapper Vanilla vs. PsychoV, LUT Strength.
- AO Debug View with each AO mode, Sky Occlusion on/off.
- *Lights Off (Debug)* and the diffuse BRDF models (the regenerated light and sun shaders run),
  sun and point light contact shadows.
- Screen Space Reflections and Global Illumination on/off. The composite must look the same as
  vanilla with both off and the composite A/B test on.
- Fog Strength 0 / 100 and Fog Hue Preservation.
- Reactive Pupils on the character screens.

Technical notes: [HANDOVER.md](HANDOVER.md).

## Credits

Same as the [FFXIV mod](../ffxiv/README.md#credits). RenoDX by ShortFuse, FFXIV mod by Ersh with a
lot of help from Pumbo, modernized and ported to the benchmark by ELITExTB.
