# RenoDX for Where Winds Meet

An HDR mod for Where Winds Meet (DirectX 12) built on [RenoDX](https://github.com/clshortfuse/renodx).
The game already outputs HDR10, but with a fixed game brightness (172 nits), a per channel highlight
roll-off that bleaches bright colors, extra black crush in its output pass and no real brightness
controls. The mod replaces the game's tone mapping and output with adjustable ones. Everything is set
in the ReShade overlay, on the RenoDX tab.

What changed in each version: [CHANGELOG.md](CHANGELOG.md).

## Installation

1. Install [ReShade](https://reshade.me) **with full add-on support** for `wwm.exe`
   (`Engine\Binaries\Win64r`).
2. Put `renodx-wherewindsmeet.addon64` next to `wwm.exe`.
3. Turn on HDR in Windows and **HDR in the game's settings**. The mod is HDR only.
4. Open the ReShade overlay (Home key) and go to the RenoDX tab. The settings are split into pages
   (Info, HDR & Color); the search field finds any setting by name.

The game builds its color grading LUT only when graphics settings change. The mod's LUT shader has to
be loaded at that moment: if the image looks clipped or too dark in the highlights after loading the
mod into a running game, change any graphics setting once (or restart the game).

## Features and settings

### Tone mapping

| Setting | Default | What it does |
|---|---|---|
| Tone Mapper | PsychoV | *Vanilla* (the game's own output, see below), *None* (no tone mapping, highlights clip at the display), *Vanilla+* (the game's per channel roll-off with Game and UI Brightness) or *PsychoV* (ShortFuse's perceptual tone mapper: hue and saturation stay stable in bright highlights). |
| Peak Brightness | display peak (or 1000 nits) | Brightest white your display can show. Detected from Windows when available. |
| Game Brightness | 203 nits | Brightness of the game's white (paper white). The game itself uses **172 nits**; set 172 for the vanilla brightness. |
| UI Brightness | 203 nits | Brightness of the UI and HUD. Replaces the game's HUD brightness setting (203 nits x 0.5 to 2). |

*Vanilla* keeps the game's look: its roll-off (at Peak Brightness, the game's own HDR peak setting
is replaced), 172 nits game white, its HUD brightness and the black crush of its output pass. The *Off* preset selects it, for comparisons.

### Color grading

| Setting | Default | What it does |
|---|---|---|
| Exposure | 1.00 | Scene brightness before tone mapping (not for Vanilla). |
| Highlights | 50 | Brightens or darkens the highlights (PsychoV). |
| Shadows | 50 | Brightens or darkens the shadows (PsychoV). |
| Contrast | 50 | Contrast around mid gray (PsychoV). |
| Saturation | 50 | Color saturation (PsychoV). |
| Hue Shift | 100 | Color of very bright lights (PsychoV). The game rolls off each channel on its own, which turns bright saturated lights yellow and white (a red-orange sun turns yellow); PsychoV keeps their own hue and pales them (pink sun). 100 = hue and saturation like Vanilla where the game rolls off, 0 = the light's own color. Brightness stays PsychoV's, colors below the roll-off are untouched. |

The game's own color grading (including its brightness setting, which works as a mid tone gamma)
stays active with every tone mapper.

### Ambient occlusion

Needs ambient occlusion on in the game's graphics settings (the mod replaces the game's AO pass).

| Setting | Default | What it does |
|---|---|---|
| AO Mode | CORTAO | *Vanilla* (the game's GTAO: 2 directions per pixel, noisy) or *CORTAO* (Daniel Isheden's ray traced screen space AO, 16 samples x 16 rays per pixel, about the same radius as the game's). |
| AO Strength | 100 | CORTAO only. 100 = the physical result; the game applies its own strength on top. |
| AO Radius | 100 | CORTAO only. Search radius relative to the game's. |
| AO Debug View | Off | Shows the AO mask (Vanilla or CORTAO) as the ambient light. Direct light and fog are still added on top, so look at shaded areas. |

## Known limitations

- HDR only: with HDR off in the game, the game's SDR path runs unchanged.
- The game's HDR screenshot conversion (SDR copy of HDR screenshots) still assumes 172 nits.
- After a game patch the shader hashes may change; until the mod is updated the affected passes fall
  back to vanilla.

## Credits

RenoDX by ShortFuse. Where Winds Meet mod by ELITExTB. PsychoV by ShortFuse. CORTAO by Daniel Isheden
(MIT, see `cortao/LICENSE`). Menu layout after Rat's
Endfield mod (MIT), as used in the FFXIV mod.

Community: [HDR Den Discord](https://discord.gg/Z7kXxw5VDR).

## For developers

Build the `renodx-wherewindsmeet` addon target (Windows, dxc, Shader Model 6.0). Technical notes,
render pipeline facts and the open list are in [HANDOVER.md](HANDOVER.md).

Manual verification in game (HDR on, RenoDX DevKit optional):
- Change a graphics setting once so the LUT builder (`0xBB93DFE8`) runs with the mod loaded.
- Switch the Tone Mapper through all four types: Vanilla must look like the game without the mod,
  Vanilla+ at 172 nits game white like Vanilla minus the black crush.
- Move Game Brightness and UI Brightness: the scene and the HUD change independently.
- Toggle the game's sharpening and upscaler: all four output variants (`0xBC56B50B`, `0x39EEABAB`,
  `0xA18C1332`, `0x2A66734A`) must react to the settings.
- AO Debug View with AO Mode Vanilla and CORTAO: the mask changes (CORTAO: less noise, contact
  shadows in corners); AO Strength and AO Radius change the CORTAO mask.
