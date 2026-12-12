# Changelog – RenoDX Where Winds Meet

Before a release, `## Unreleased` is renamed to the version.

## Unreleased

### Added
- **Tone Mapper**: *Vanilla*, *None*, *Vanilla+* (the game's roll-off with Game and UI Brightness) and
  *PsychoV* (default). The game's color grading LUT no longer bakes in the peak roll-off; it runs per
  pixel in the tone map pass and follows the settings live.
- **Peak Brightness** (detected from Windows), **Game Brightness** (default 203 nits, the game uses
  172) and **UI Brightness** (default 203 nits, replaces the game's HUD brightness).
- **Color grading** for PsychoV: Exposure, Highlights, Shadows, Contrast, Saturation.
- **Hue Shift** (PsychoV, default 100): bright lights get the hue and saturation of the game's roll-off
  (yellow sunset sun instead of PsychoV's pink), brightness stays PsychoV's.
- **Ambient occlusion**: *CORTAO* (default) replaces the game's GTAO, with AO Strength and AO Radius;
  **AO Debug View** shows the AO mask (also for the game's AO). Needs AO on in the game. CORTAO uses
  the game's blue noise, so TAA and the upscalers resolve it smoothly.
- Settings menu with pages and search (from the FFXIV mod).

### Fixed
- Vanilla tone mapper flickered: it read the game's peak from a cbuffer field the game doesn't fill
  in that pass. Vanilla now uses Peak Brightness.
- Settings had no effect: the injection was skipped because the game's root signature already has
  root constants.
- Black crush below about 3 nits from the game's output pass (ACES fit + inexact inverse); only the
  Vanilla tone mapper keeps it.
