# RenoDX for the Final Fantasy XIV Dawntrail Benchmark

A port of the [FFXIV mod](../ffxiv/README.md) to the official *FINAL FANTASY XIV: Dawntrail
Benchmark* (DirectX 11). The benchmark runs an older build of the game (7.0), so several shaders
differ from the live game and the mod needs its own addon. Everything is set in the ReShade overlay,
on the RenoDX tab.

## Installation

1. Install [ReShade](https://reshade.me) **with full add-on support** for
   `game\ffxiv_dx11.exe` in the benchmark folder.
2. Put `renodx-ffxivbenchmark.addon64` next to that `ffxiv_dx11.exe`.
3. Turn on HDR in Windows (on an SDR display the mod runs at fixed 80 nits).
4. In the benchmark's graphics settings, turn on **ambient occlusion**: the mod's AO and the motion
   blur take their inputs from the game's AO passes.
5. Open the ReShade overlay (Home key) and go to the RenoDX tab.

## Features

The same settings as the FFXIV mod (see its README for each slider), except:

| Feature | In the benchmark |
|---|---|
| Tone mapping, color grading, white point, Hue Shift | yes (the benchmark's LUT pass has no 7.2 LUT blend) |
| Vignette, Sharpening (RCAS), Film Grain, ReShade Before UI | yes |
| Remove Cutscene Letterbox | yes (only the bars; the benchmark's overlay is kept) |
| Bloom (Vanilla and Pyramid, threshold, knee, radius, saturation) | yes |
| Motion Blur | yes |
| Ambient occlusion: GT-VBAO (half / full res), CORTAO, Debug View | yes |
| Sky Occlusion | no: the benchmark binds no camera constants in the AO passes (and stores view space normals) |
| Lighting (Experimental): diffuse BRDF, contact shadows | no: the benchmark's light shaders are a different design (7.0 G-buffer, sun drawn per cascade) |
| Output scRGB / HDR10 | yes |

Settings live in the benchmark's own ReShade configuration, apart from the game's.

## Verification

Build the `ffxivbenchmark` target (Windows, fxc, Shader Model 5.0) and check in the benchmark:

- Tone Mapper Vanilla vs. PsychoV, the LUT Strength slider (the LUT runs in the benchmark scenes,
  not on the character screens).
- AO Debug View with each AO mode and both resolutions (GT-VBAO); no dark halos or black screen.
- Bloom Type Vanilla and Pyramid, Bloom 0 / 100 / 200.
- Motion Blur, Film Grain, Sharpening, ReShade Before UI, Remove Cutscene Letterbox (21:9 display).
- Character select and character creation (same passes, no LUT).

Technical notes: [HANDOVER.md](HANDOVER.md).
