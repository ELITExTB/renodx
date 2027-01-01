# Changelog – RenoDX Baldur's Gate 3 (Vulkan)

Unofficial builds of [Forge's](https://github.com/SGTForgery/renodx/tree/Vulkan/src/games/baldursgate3-vk)
BG3 Vulkan mod with fixes for the current game version, until they land upstream
([PR #2](https://github.com/SGTForgery/renodx/pull/2)).

Each release takes its notes from the section matching its tag (`bg3-vk-v1.0.0` -> `## 1.0.0`).

## 1.1.1

### Fixed
- **Black flickering on AMD RDNA 4 under Linux** (by Khazar): shadowed surfaces, foliage, distant
  trees, fire and smoke flickered solid black, even with the preset set to Off (seen on an
  RX 9070 XT with Mesa RADV). The addon also upgraded textures the game writes to from compute
  shaders; those are left alone now.

### Changed
- **Smaller addon** (by Khazar): 35 unmodified copies of the game's own shaders are no longer built
  into it.

## 1.1.0

### Changed
- **Saturation slider reworked** (by Khazar): raising it no longer turns sunlit scenes yellow or
  makes colors look neon. Muted colors get a natural boost, already vivid ones roll off gently.
  Try 70-85 for fuller colors; 50 is still neutral, 0 is grayscale. If you had changed
  Saturation before, set it again, the same value looks different now.

## 1.0.0

First release with fixes for the current game version. Install: ReShade with addon support on the
Vulkan renderer, put `renodx-baldursgate3-vk.addon64` next to `bg3.exe` (in `bin`) and replace any
older `renodx-baldursgate3-vk.addon64`. Turn on HDR in the game settings.

### Fixes
- **Game no longer hangs at ~95% loading.** Five shaders read a descriptor set the addon never
  creates; the AMD driver hung on them. Also backs out unfinished temporal shadow code from upstream
  that had the same problem.
- **Peak Brightness, Game Brightness and the other tone mapping sliders work again.** Since a game
  patch the final HDR output runs through compute shaders the mod didn't replace; the RenoDX tone
  mapper now runs there.
- **No more black squares** spreading over the image, and no more black pixels in flames. Floors
  facing the camera produced broken normals that the bloom blew up into black blocks.
- Decompiled shader dumps were built into the addon by accident and replaced real game shaders.

### Known issues
- Forge's improvements for hair, foliage motion vectors and sun shadow resolve are turned off for
  now; they need a part of the mod that isn't finished yet.
- Use an upscaler or anti-aliasing (DLSS, FSR, TAA). Without any AA some shadows flicker.

### Credits
Original mod by Forge (SGTForgery). RenoDX by ShortFuse.
