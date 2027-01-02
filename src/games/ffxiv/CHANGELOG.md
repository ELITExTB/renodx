# Changelog – RenoDX Final Fantasy XIV (modernize)

Each release takes its notes from the section matching its tag (`ffxiv-v1.0.0` -> `## 1.0.0`).
Before a release, `## Unreleased` is renamed to the version.

## Unreleased

### Added
- **Light Shafts** (Lights, off by default): sun and moon light up the air and shine in shafts between trees and
  buildings. 100 is a good start. Where nothing casts shadows it looks like a light haze. Hair, glass and effects
  get no shafts. Costs about 0.5 ms (RX 7900 XTX, 3440x1440).
- **Author's Choice** (Info page, next to Reset All): sets the active preset to the look the mod's author plays with,
  nearly everything on. Brightness, output, letterbox and the options on the Info page stay as they are.
- **Lens Shape** (Blur, with Depth of Field on Bokeh): the discs as the upright ovals of an anamorphic film lens or as
  the rings of a mirror telephoto lens. Circle by default, as before.

### Changed
- **Bokeh Size** goes up to 1000 (400 before), very large discs are smoother inside.
- **New defaults**: only the HDR tone mapping (PsychoV) is on, everything else is off or vanilla. That turns off
  CORTAO, the Hammon diffuse shading, Contact Shadows, Water Reflections and Reactive Pupils, which were on before.
  Saved settings keep their values. Settings missing in presets from older versions, presets you never used and Reset
  All get the new defaults: turn the effects on one by one, or use Author's Choice.
- Lighting, Parallax Mapping, Rain Puddles, Rain and Snowfall and Puddles and Snow are no longer marked as
  experimental. Snow Cover still is.

### Fixed
- **Depth of field in cutscenes**: characters in front of a blurred background had jagged edges, in vanilla too. The game
  decides how blurred a pixel is at half the resolution, now every pixel has its own (**Full Resolution Edges** on the
  Blur page, on by default, also with Depth of Field on Vanilla).
- **Bokeh depth of field**: the colors of something sharp no longer get into the blur around it, and the background
  between fine strands of hair is blurred too.
- The preset **Off** left **Water Reflections**, **Remove Cutscene Letterbox** and **ReShade Before UI** on.

## 1.18.0

**Shader packs:** materials v2.1, point lights v2.1, parallax v2.1. Unchanged since 1.16.0: if you have them, only
replace `renodx-ffxiv.addon64`.

### Added
- **Water Sky** (Reflections, with Water Reflections on): water reflects the real sky with its clouds and, at night,
  its stars, with the full waves, also when you look down at it. Before, it showed a blurred environment map wherever
  the reflections found nothing on screen. In caves and under roofs that one stays. Moon and sun are not in the
  reflected sky.
  100 by default, 0 = as before.
- **Water Full Resolution** (Reflections, with Water Reflections on, on by default): the water reflections are traced
  for every pixel instead of every fourth, with finer edges, waves and stars. Costs 0.3 to 0.5 ms with water in the
  picture (RX 7900 XTX, 3440x1440) and about 100 MB of graphics memory at that size. Off = as before.
- **Water Rain Ripples** (Reflections, with Water Sky on): while it rains, drops leave rings on lakes, rivers and the
  sea near the camera, also with Rain Puddles off. 50 by default, 0 = no rings.

### Changed
- The water settings have their own heading on the Reflections page.

### Fixed
- **Water Waves**: far reflections no longer come loose from the shore or turn upside down at some camera angles.
- Some water had no reflections at all, also without the mod, most of it in Tulliyollal. It reflects now, with Water
  Full Resolution, Water Waves or Water Sky on.
- **GT-VBAO** with Thickness Mode Auto: no more faint bands in soft shadows, most visible on Low.
- **Bokeh depth of field**: some cutscene shots were blurred completely, faces too. The game lays a weak blur over the
  whole picture there, it stays as mild as in vanilla now. Where something is in focus, the bokeh looks as before.

## 1.17.0

### Added
- **Bokeh depth of field** (Depth of Field on the new Blur page, off by default): cutscenes and the group pose blur
  with round discs like a lens instead of the game's soft blur. Calculated in HDR, without the group pose's cut of
  bright colors: lamps and the sun become bright discs. Bokeh Size sets how large they are (100 = as wide as the
  game's blur). Motion Blur is on the Blur page too.
- **Water Waves** (Reflections, with Water Reflections on): the waves bend the water reflections, so they break up
  and stretch on moving water. Before, ships and buildings were reflected as if the water was flat. 50 by default,
  0 = as before.

### Fixed
- **Snow Cover**: other weather with many falling particles, as in some cutscenes, no longer counts as snow.

## 1.16.0

### Changed
- **Menu with tabs on the left**: eleven pages (e.g. Image, AO & Sky, Reflections, Weather, Lights)
  instead of five long ones. Fog is on the Weather page. The list and the page scroll on their own, and the
  sliders adapt to the window, so it can be made narrow and the game stays visible next to it.
  Contact Shadows have their own section with shorter names (Length, Thickness, Strength, Point
  Lights, Shadow Mask), Point Light Specular Scope is now Specular Scope. Saved settings are kept.
- Removed the test switch Replace Composite (Debug), no longer needed. The Debug Views of Screen
  Space Reflections and Global Illumination are only shown in the Advanced mode, and the Simple mode
  turns all debug views off (the choice is kept for Advanced).
- **Faster Sky Occlusion** (same look): the shadow cascades are scattered into the height maps
  four texels at a time with one write per block, the far map is skipped when the near map covers
  the range, the height map mips are built in one pass, and CORTAO's sky test and the horizon
  search do less math per pixel. In the Evercold benchmark (3440x1440) its passes went from about
  0.8 to 0.4 ms.
- **Faster Screen Space Reflections** (same look): 8x8 tiles without a reflective surface are
  skipped by the trace, resolve, temporal and blur passes instead of copying zeros through several
  full resolution targets, and the resolve and temporal passes write each pixel once. In the
  benchmark SSR went from 1.0 to 0.46 ms in light scenes and from 1.4 to 1.14 ms in heavy ones.
- Performance page: Sky Occlusion and Screen Space Reflections are split into their passes, and
  CORTAO's main pass has its own row.
- **Prism 1.1.1**: upgraded from Prism 1.0.0 to v1.1.1 (replaces *Blowout* with 3-matrix midpoint
  **Attenuation** in Tone Mapping, default 0.50, with derived low/mid/high insets for BT.2020 and
  High Integration as well as Prism Default and Custom 1/2 pastes; v1.0 saved custom slots migrate
  automatically). Prism's grading sliders now follow Jon's recommended UI order.
- **Save Scene EXR** moved from Display Output to Prism's Custom 1 / 2, next to the button that opens
  Jon's tool (now **Open Prism Tool**).
- **Info page**: the "Open release page" button has its own line, it was cut off in a narrow window.

### Added
- **Snow Cover** (Weather page, off by default): snow stays on everything that faces the sky while the game
  lets it snow: first a thin dusting everywhere, then a closed cover that gets deeper over about 90 seconds,
  and melts afterwards. It starts over after a loading screen. Not under roofs, bridges and trees (needs Sky Occlusion), on water or characters.
- **Follow Relief** (Weather page): puddles gather in the joints between the stones first and leave their tops
  for last, on floors with the game's parallax mapping, and the structure of the ground shows through the snow
  until it is deep. Needs `renodx\ffxiv-parallax.pak`.
  All three packs are v2.1 now: update them together with the add-on, older ones are no longer loaded.
- **Rain Puddles** (Weather page, off by default): puddles on level ground while it rains, on every
  ground of the world, following the game's own wetness. They mirror the scene with Screen Space
  Reflections on, and rain drops leave rings in them (Rain Ripples) instead of the game's splashes.
  After a loading screen they start at zero and grow within a minute.
  Amount and Size are adjustable, and Dry Under Cover keeps the ground under roofs, bridges and trees
  dry, and the game's rain, splashes and snow out (needs Sky Occlusion). About 0.4 ms at 3440x1440,
  0.3 without rings.
- **Lit by Lamps** (Weather page, off by default): lanterns and other lamps light falling rain, its splashes
  and snow flakes, most of all with the lamp behind them. In the vanilla game they have the same color
  everywhere. Without shadows. Less than 0.1 ms at 3440x1440.
- **PsychoV39**: ShortFuse's new version of PsychoV replaces the old one (35). Hue Shift now happens
  before its tone curve: bright lights take the hue the game's clip gives them (purple neon pink, fire
  yellow) without changing their brightness, so PsychoV no longer needs Hue Shift White and Hue Shift
  Brightness (RenoDRT and Prism keep them). Highlights and Shadows are smoother, tuned sliders look a
  little different. New in Advanced: **Midtones** (contrast around mid gray), **Flare** (deeper darkest
  shadows) and **Cone Bleach**.
- **Thickness Mode: Auto** (GT-VBAO Full, optional, Fixed stays the default): every occluder gets
  its own thickness from its extent on screen, so light reaches behind thin objects (posts,
  railings, leaves) while walls and large objects stay solid. Costs about 2 ms more at 3440x1440.
- **Global Illumination: Thickness Mode Auto** (Advanced, the new default; Fixed is the old look):
  the same per object thickness for the bounce light, so thin objects block less of it behind
  them. Costs almost nothing (about 0.07 ms at 3440x1440).
- **Ambient Occlusion: partly transparent grass and bushes** (Thickness Mode Auto): sectors behind
  grass or a bush keep half of the light, behind several a quarter, instead of the dark carpets
  dense vegetation got. "Auto, Solid Foliage" keeps them solid for comparison. Tree leaves aren't
  marked by the game and stay solid.
- **Ambient Occlusion foliage fixes** (Melchior's review): a single bush now counts as one foliage
  layer (half the light) instead of two (its samples overlap), and a solid hit on the other slice
  side is no longer cleared by foliage in the same step. Auto Thickness does fewer divisions and
  square roots per sample (same look).
- **Global Illumination Auto Thickness:** samples only send light from their own part of the
  occluder; the hidden back extension to the occluder start only occludes (could light specks on
  shaded pillars).
- **Fast Rough Rays** (Screen Space Reflections, off by default): faster reflections on rough
  surfaces through a shorter search; distant reflections on rough floors fade out earlier.
- **Multi-Bounce AO** (Ambient Occlusion, On/Off, off by default): Jimenez et al. (2016)
  multi-bounce diffuse AO in the background composite, so bright and colored corners on terrain,
  buildings and props stay lighter and richer instead of turning gray. Specular occlusion stays
  scalar; characters are not affected.
- **Bent Normals & Specular Occlusion** (Ambient Occlusion, On/Off each, off by default; requires
  CORTAO or GT-VBAO Full): computes spatially and temporally filtered view-space bent normals
  (including CORTAO's sky occlusion) in a dedicated full-res target and uses them in the background
  composite to steer the diffuse ambient SH probes, bend rough cubemap reflections (by roughness²),
  and apply cone-based specular occlusion to cubemap reflections (plus a *Bent Normals* AO debug
  view).
- **External Shader Packs** (`shader_pack.hpp`, `scripts/shader_pack.py`, RXMP v4 typed LZMS archives
  placed in `renodx\` next to the add-on; status shown on the Info page):
  - `renodx\ffxiv-materials.pak` (`scripts/build_material_pack.py`): all 3,997 patched
    character/object material shaders (bent normals, specular occlusion, Jimenez multi-bounce AO,
    preserving reactive pupils on the 32 overlapping iris shaders).
  - `renodx\ffxiv-point-lights.pak` (`scripts/build_point_light_pack.py`): all 1,572 local
    point/spot/area light shaders moved out of the embedded binary (~35 MB → ~8.9 MB compressed),
    shrinking `renodx-ffxiv.addon64` from ~41 MB to ~6 MB and cutting clean build times dramatically
    while keeping the 8 shadowless sun variants embedded. Sky Occlusion pauses cleanly when this pack
    is absent so vanilla local lights are never darkened by sky-occluded AO.
  - Every pack carries its own version (e.g. `v2.1`, shown on the Info page). One that doesn't fit the add-on isn't
    loaded, and the Info page says which of the two to update.
- **Parallax Mapping** (Lights, off by default; needs `renodx\ffxiv-parallax.pak`,
  `scripts/build_parallax_pack.py`, all 1,632 background materials with a relief):
  - *Improved Parallax*: finer steps with a refined hit and a later fade out for the raised stones and
    joints of floors and walls, with a Depth slider.
  - *Self Shadows*: the sun and moon cast shadows inside the relief, also with the vanilla one.
- **Point Light Specular** (Lighting, 0–100%, 100 = vanilla; Scope: *Floors* / *Smooth World* /
  *World (Non-Metallic)*): scales only the specular highlight of local point, spot and area lights
  (`o1`) on non-metallic world surfaces (*Floors* targets upward-facing surfaces including
  horizontal furniture tops; *Smooth World* uses the stored SSR Max Roughness cutoff), so
  artificial glossy blobs can be toned down or removed in favor of real SSR reflections while
  keeping diffuse light, shadows, sun specular, characters/monsters, semi-transparent draws and
  metallic surfaces protected (metallic protection scales with metallic).

### Fixed
- Sky Occlusion works again with BetterShadows' higher shadow map resolutions (its cascade atlas
  isn't a multiple of 16 texels wide, which the faster scatter had started to require).
- GT-VBAO: an occluder entirely beyond the horizon no longer blocks a sliver of sky.
- Global Illumination: thin objects in front of a lit wall (railings, branches) no longer take the
  wall's bounce light.
- More robust against failures: the mod's composite falls back to the game's when its probes
  can't be prepared, a failed fog copy no longer leaves an old texture bound, and a shader missing
  after a game patch no longer stops the addon from loading.

## 1.15.0

### Changed
- **Prism 1.0** (Jon's tone mapper, now MIT licensed) replaces the preview version, and Prism is
  no longer Advanced-only or experimental. It has its own grading controls, in Jon's units as in
  his Prism Primary Tool: Highlight Intensity, Shadow Brightness, Contrast, Deep Shadow,
  Saturation, Highlight Saturation, Blowout, and in Advanced mode Contrast Function, Highlight
  Definition, Shadow Softness, Anchor In / Out, Shoulder (Reinhard / Rolloff), Compression, White
  Clip, Input Gamut, Output Gamut (Auto = Display P3 in HDR, BT.709 in SDR as before) and the Gamut
  Expansion Guard. Prism Default is now Prism 1.0's default primaries.
- **Each tone mapper keeps its own grading settings**: PsychoV, RenoDRT and Prism no longer share
  Highlights, Shadows, Contrast, Saturation, LUT Strength, Black Floor Offset, the Hue Shift
  sliders and the others, so tuning one doesn't change the others. Your current values carry over
  to all three once.

### Added
- **Prism: Apply the tool's grading**: after pasting Copy HLSL from Jon's tool into Custom 1 / 2,
  a button sets Prism's sliders to the grading values in the text as well (not the peak, which
  comes from your display settings).
- **Performance page**: a fifth menu page (right of Lighting) shows the GPU time of the mod's passes
  (AO, Sky Occlusion, GI, SSR, Bloom, Motion Blur, Sharpening / Grain) and of the game passes that
  run the mod's shaders (AO, lights, composite, fog, bloom, tone map, water), like ReShade's statistics for
  its effects: average and maximum per frame, share of the GPU frame, CPU time of the mod's work.
  Measured only while the page is open. *Start recording* writes every frame to a CSV file next to
  the add-on, also with the menu closed, e.g. for a whole benchmark run.
- **Update check (opt-in)**: the first time you open the menu, the Info page asks whether the mod
  may check for updates (a yellow dot on the Info button until you answer). With Yes it asks
  GitHub once per game start whether a newer release exists; a green dot on the Info button and a
  link on the Info page show it. Nothing else is sent, and you can switch it off on the Info page.
- The Info page shows the release version (for example v1.15.0) instead of a build date.
- **Bloom Type Convolution**: like Glare (tight core, long veil), but the stars of very bright
  lights are a real 2D convolution (FFT): six smooth rays and a faint colored ring around lamps,
  the sun and neon. Glare and Glare Length work as in Glare; Glare 0 skips the convolution.
  Costs a bit more GPU time and about 36 MB of video memory, only while selected.

### Fixed
- **Object Motion Blur smeared your own character** (reported by Red): a character the camera
  follows barely moves on screen, but its blur was taken from its motion through the world, so it
  smeared like the background would. Now every pixel blurs along its real screen motion; Object
  Motion Blur sets how much for things moving on their own, Camera Motion Blur for the rest. Your
  character stays sharp while running, swinging arms, weapons and passing NPCs still blur.
- **Performance page sometimes never started measuring** (stuck on "Measuring...", recordings
  with 0 frames) until a ReShade screenshot: the driver reported a frame as done before its
  timestamps were, so every frame was thrown away. A frame is now read once all its timings are in,
  overdue ones are flushed (without waiting) or given up. The page also counts only the game
  window's frames, not those of Dalamud windows outside it, and shows why it is still waiting.

## 1.14.0

### Added
- **Auto Exposure** (Color Grading, asked for by Spleenczar): the game's auto exposure (eye
  adaptation), how much it brightens the image when the view gets darker, e.g. looking at the
  night sky, which lifts the blacks to gray. 100 = vanilla, 0 = the exposure stays at the game's
  lowest (1.0 in most places). Bloom and effects follow it; Reactive Pupils keep reacting to the
  vanilla exposure. At low values set Black Floor Offset to 0, or dark areas get too dark.
- **Hue Shift White** and **Hue Shift Brightness** (Advanced): how white very bright lights are
  paled (default 80, close to vanilla; lower keeps a tint, e.g. pink neon instead of white) and how
  much brighter a paled light gets for the color it loses.
- **Prism Primaries Custom 2**: a second slot for your own primaries from Jon's Prism Primary
  Tool, to compare two in game (Custom 1 keeps what you pasted before).

### Changed
- **Hue Shift brightness**: lights Hue Shift pales (purple neon) no longer get far brighter than
  their own color. Their strongest channel used to be kept, so a purple neon tube turned white at its
  blue channel's level: about 4x the luminance (PsychoV at peak 10000: 1650 -> 7060 nits). Now the
  tone mapper's lightness is kept, raised a little for the color taken away (saturated colors look
  brighter than they measure).

## 1.13.0

### Added
- **Bloom Type Glare** (concept by Melchior): bloom like a lens or the eye, with a tight core and a
  long faint veil (Bloom Radius moves between them); very bright lights (lamps, the sun,
  neon) throw six rayed stars. New sliders **Glare** and **Glare Length** for the rays.
- **Bloom settings per type**: Vanilla, Pyramid and Glare each keep their own Bloom, Saturation,
  Threshold Lift, Knee and Radius (like the AO modes), so they can be compared as each is set up.
  Vanilla keeps the values set so far; Pyramid starts from the defaults.
- **Prism Primaries** (Advanced, Prism only, for testing): Prism's working primaries. BT.2020 (the
  current neutral ones), High Integration (suggested by Jon for FFXIV), Prism Default or **Custom**:
  set up your own in Jon's Prism Primary Tool (button in the menu opens it), press Copy HLSL and
  paste the text into the field below. Saved globally, not per preset.

### Fixed
- **Prism lost from presets in Simple mode**: once the menu had been open in Simple mode, loading
  a preset with Prism (by hotkey, the preset buttons or Remember Last Preset) switched it to RenoDRT,
  and the next change saved it that way. Prism is now only hidden from the slider itself.
- **Sharpening and film grain with ReShade Before UI**: when ReShade Before UI's passes couldn't be
  set up (back buffer of another size, mode switches), sharpening and film grain were dropped too.
- **Reset All** applies the settings that depend on others (AO mode values, sky occlusion, BRDF,
  point light shadows) right away instead of a frame later.
- **Fullscreen resolution change with ReShade Before UI**: switching resolution in fullscreen could
  fail with ReShade Before UI on; the game kept the old size, its image shifted to the left and the
  rest of the screen smeared. Its view of the back buffer is now released before the resize.

## 1.12.0

### Changed
- **Screen Space Reflections, stage 2**: rays now follow the surface's roughness (GGX, sampled at
  half resolution, a different pixel of each 2x2 block every frame), are resolved at full
  resolution from their neighbors (only the same plane, similar normal and roughness; single
  bright hits damped) and averaged over frames (last frame's reflection found on the surface and
  at the reflection's mirror image, clamped to the current frame so nothing trails), then blurred
  in proportion to roughness (near mirrors stay sharp). Saturated neon (blue, violet, red) no
  longer slips through as single colored pixels, and rough surfaces read the scene's color
  prefiltered to their reflection's spread instead of single pixels. Replaces the
  blurred mip pyramid and the grazing stretch, which smeared bright edges into vertical lines on
  stair fronts. Debug View gets **Raw Trace** (the rays), **Resolved** (before the frame average)
  and **History** (where last frame's reflection was found).

### Added
- **Water Reflections** (Screen Space Reflections section, on by default): the game's own water
  reflections, improved. Its trace now takes twice the steps, keeps far hits at full confidence and
  refines the hit point, and the new **Water Sharpness** slider (default 75) shows the sharp
  result instead of the blurred copy the game mostly showed (0 = vanilla). Ships, rocks and buildings show in the
  water instead of a faint smear. Needs Real-time Reflections in the game's settings; still half
  resolution, waves distort it as before.
- **Prism tone mapper** by Jon (experimental, Advanced settings only) as a fifth Tone Mapper option:
  tonal grading and a smooth shoulder per channel in BT.2020, gamut compressed to Display P3 in HDR
  (BT.709 on SDR displays). Exposure, Highlights, Shadows, Contrast, Saturation, Highlight
  Saturation, Blowout, Flare and White Clip work with it. For now it needs **Hue Shift at 100**
  (the default) so bright neon pales like in SDR; once its primaries are tuned for FFXIV, that won't
  be needed anymore. PsychoV stays the default.

- **Save Scene EXR** (Display Output, Advanced): saves the image the tone mappers get as an
  OpenEXR file in the game folder (scene linear BT.709, game white = 1, no UI, before exposure, Hue
  Shift and LUTs), to tune tone mappers outside the game, e.g. Prism's primaries in Jon's Prism
  Primary & Grading Tester (https://oopydoopy.github.io/Prism-Primary-Tool/). The frame after the
  click shows the raw image once.

### Fixed
- **Screen Space Reflections lit up in motion**: a hit takes its color from last frame's image at
  the reprojected position; while the camera moved, that could be next to or behind the hit surface
  (a thin dark tree took the bright wall behind it, and its reflection glowed). Hits now keep their
  color only if last frame saw the same surface there, else the cubemap stays. New Debug View
  option **Reprojection** shows that check for every pixel.
- **Global Illumination: light from behind edges in motion**: the bounce light took last frame's
  image at the reprojected position the same way; while the camera moved, the edge of a character
  or pillar could take the light of the wall behind it. It now only takes light where last frame
  saw the same surface (the same check as the reflections, sharing one copy of last frame's
  positions).
- **Hue Shift: bright saturated neon too dark**: the pale SDR color now keeps the strongest channel
  of the tone mapped color instead of its lightness, as the clip does. Blue/purple neon the tone
  mapper took to the peak in one channel ended up at a third of its brightness (RenoDRT per channel:
  240 nits on a pillar that None shows at 680).
- **Tone mapper None shows the game's signal untouched**: Hue Shift no longer runs there (it
  changed the brightness of saturated lights, so None measured 1800 or 10,000 nits on the same
  neon depending on the Hue Shift version). Use None with a measuring tool for raw game values.
- **White Clip tooltip**: RenoDRT never goes below Peak / Game Brightness, lower values act like it.

### Known issues
- **Motion blur at the screen edges** (reported by Tjoma): motion blur affects the right side and a
  thin line at the bottom left of the screen; turning Motion Blur off makes it go away. Not
  reproduced yet, still being investigated.

## 1.11.1

### Changed
- **Hue Shift closer to SDR**: lights the game clips now take both hue and saturation from the
  clipped SDR color (brightness stays HDR), blended in by how far they go past the clip; unclipped
  colors are no longer touched. Before, neon stayed bluer and much more saturated than in SDR
  (measured on purple neon: SDR 313 deg, PsychoV 301 deg with 1.4x, RenoDRT 302 deg with 2.3x the
  saturation). RenoDRT's Blowout is no longer needed for this.

## 1.11.0

### Added
- **Screen Space Reflections** (Lighting, experimental, off by default): glossy floors, wet stone
  and metal reflect what is on screen instead of the game's environment map, blurred by roughness
  and stretched at grazing angles. Rays skip empty screen areas through a Hi-Z depth pyramid
  (cheap long reflections, no missed thin objects between steps). Strength, Quality (search limit
  48/96/160), Max Roughness and a Debug View. Replaces the game's own Real-time Reflections on the
  world while on (water keeps them) and skips their passes. About 1 ms at 3440x1440.
- **Replace Composite (Debug)** (Screen Space Reflections, Advanced): test switch that runs the
  mod's copy of the game's world composite shader; the image must look exactly the same on and off.

### Changed
- **GT-VBAO faster**: the open part of each slice is integrated per run of open sectors instead of
  sector by sector (same result, about 2 to 6 instead of 33 evaluations per slice).
- **Global Illumination reacts faster**: the accumulated bounce light is clamped to the current
  frame's neighborhood, so it no longer trails behind lights switching on or off and moving
  characters.

## 1.10.0

### Added
- **Vanilla AO at full resolution, with Sky Occlusion** (tester request): the AO mode *Vanilla*
  now has its own Resolution switch (Advanced, default Half = unchanged). *Full* runs the game's
  own XeGTAO (same algorithm and settings, 6 directions x 3 steps) at full resolution in the mod's
  passes, like GT-VBAO Full, and unlocks the Sky Occlusion settings for Vanilla. Vanilla keeps its
  own Sky Occlusion values; GT-VBAO's Resolution keeps the old setting.
- **Camera / Object Motion Blur** (request from the Discord): the motion blur can now be split
  into the camera's part (turning, moving) and the objects' own motion (characters, mounts, NPCs).
  Camera Motion Blur 0 keeps only per object blur. Both default to 100 (as before).
- **Fog Strength and Fog Hue Preservation** (Effects page, idea from Rat's Endfield mod): Strength
  scales the opacity of the game's distance and height fog. Hue Preservation lets fogged surfaces
  keep their own hue and part of their saturation instead of the fog's tint, with the brightness
  of the vanilla fog. Both act on the game's fullscreen fog (terrain, buildings, characters);
  water, glass and effects fog themselves and keep the vanilla fog. At the defaults (100 / 0) the
  game's fog pass isn't touched.

### Changed
- **Hue Shift reworked**: bright neon (Solution Nine) turned nearly white with PsychoV since 1.8.0,
  and the cores of bright lights had no vanilla hue to follow. Hue Shift now changes only the hue,
  after the tone mapper, towards a soft per channel curve (Uncharted 2, as the original RenoDX
  FFXIV mod does) instead of the hard vanilla clip: neon gets most of the vanilla pink, light cores
  keep a hue instead of going white or blue, skin and blonde hair shift only slightly towards
  yellow. Saturation and brightness stay with the tone mapper, the same for PsychoV and RenoDRT.
- **Slider ranges**: Film Grain now goes up to 100 (was 200), GI Strength up to 500 (was 1000),
  the higher values were leftovers from testing.

### Fixed
- **Back buffer detection after depth only passes**: binding only a depth buffer (no render
  target) kept the previous render targets as "current", so a following draw could be taken for
  a draw into the back buffer (scene copy hook for film grain/sharpening/ReShade before UI,
  cutscene letterbox removal). Framework fix taken from upstream RenoDX (`38d52962`).

## 1.9.0

### Added
- **Global illumination (experimental, off by default)**: screen space bounce light. Lit surfaces
  light their surroundings in their own color (a fireplace tints the wall behind it, sunlit ground
  brightens doors and walls), using the previous frame's image (visibility bitmask after
  Therrien et al., own implementation). Added to the game's light buffer before the composite, so
  every material gets it in its own color. Strength (default 200), radius, quality and a debug
  view on the Lighting page; about 1 ms at 3440x1440 with the defaults.
- **Preset hotkeys** (Info page, unbound by default): one key each for Off and presets 1 to 3,
  optionally with Ctrl, Shift or Alt; switch presets without opening the overlay.

### Changed
- **Remember Last Preset** (Info page, off by default): the game starts on preset 1 again, like
  other RenoDX mods; turn it on to restore the preset that was active when you quit (1.8.1
  always restored it).

## 1.8.1

### Changed
- **New settings menu**: pages (Info, HDR & Color, Effects, Lighting) instead of one
  long list, a search field over all settings, and an **Info** page with your setup (GPU, driver,
  display, output, tone mapper, the brightness values in use, versions of the mod, ReShade,
  Dalamud and DLSS) and a "Copy all" button for bug reports. Layout after Rat's Endfield mod.

### Fixed
- The selected **preset** is remembered: after a restart the game starts on the preset that was
  active when you quit, instead of always on preset 1 (RenoDX itself doesn't store it).

## 1.8.0

### Added
- **RenoDRT** as a fourth tone mapper next to PsychoV, with its options: curve (Reinhard or
  Neutwo), scaling (luminance, per channel, max channel), working color space, hue processor, hue
  correction, white clip, clamps (Advanced), and highlight saturation, blowout and flare in Color
  Grading. Exposure, highlights, shadows, contrast and saturation are shared with PsychoV.

### Fixed
- **Hue Shift** turned brightly lit blonde hair lime green (e.g. in gpose). It now takes the
  saturation of the vanilla look along with its hue, so highlights that vanilla shows pale stay
  pale instead of becoming a saturated yellow green. Brightness stays HDR.

## 1.7.0

### Added
- **Reactive Pupils** (new Characters section): pupils narrow in bright light and widen in the
  dark, following the game's eye adaptation (vanilla pupils never change). Works with every race,
  iris size and pupil shape. With strength slider; on by default.

### Fixed
- **Sky Occlusion**: lamps with their own shadows (e.g. Ul'dah at night) no longer flicker on the
  ground as you walk up to them, and the sky occlusion no longer darkens their light. Their shadow
  masks multiplied in the AO including the sky term, which is meant for the ambient light only.
- **AO, bloom pyramid and sky occlusion** no longer stop working when another tool creates and
  destroys extra D3D11 devices after the game's own (seen with OptiScaler in the Dawntrail benchmark;
  the game itself isn't affected so far). Their compute passes stay on the game's device.

## 1.6.0

### Added
- **Sharpening** (Effects): AMD FidelityFX RCAS after the upscaler (DLSS, FSR) and before the film
  grain and the UI, in HDR. Default 0 (off). With ReShade Before UI it runs before the ReShade
  effects. Don't combine it with the upscaler's own sharpening (e.g. OptiScaler).

### Fixed
- **Sky Occlusion with CORTAO**: less noise on walls and ceilings under cover (the light from below is
  now reduced by its exact expected amount instead of random per ray, whose pattern lined up with
  CORTAO's own ray pattern), and on flat surfaces each pixel uses its own horizons again (they could
  come from 2 pixels up-left).
- **AO settings** apply in the same frame as the change, also when resetting a single slider or
  switching presets (they lagged one frame before).
- **Lights** replaced only for the sky occlusion (Diffuse BRDF Lambert, no point light contact
  shadows) skip the work they don't need.
- **Film Grain** is applied after the upscaler (DLSS, FSR) instead of in the tone map: DLSS
  accumulated the grain over frames, so it looked smeared, ghosted and seemed to update only a few
  times per second; with FSR1 it was scaled up and looked coarser. It now always has the output
  resolution and changes every frame. With ReShade Before UI it comes after the ReShade effects.
  (Thanks B01scout.)
- **ReShade Before UI**: the image no longer changes in other places while it is on (some bright
  haze, glow and ground looked darker). The passes behind the upscaler (also film grain and
  sharpening) now restore all of the game's render state afterwards; the game reuses state it
  thinks is still bound.

### Changed
- **Sky Occlusion** is an on/off switch with its own **Sky Occlusion Strength** slider below it
  (default 30; 100 is the full physical amount, too dark in many interiors). Separate per AO mode
  as before. If you had it on, switch it on again once after the update.
- **Debug options** moved out of the regular choices into their own switches (Advanced only):
  *Lights Off (Debug)* below Diffuse BRDF, *Point Light Shadow Mask (Debug)* below Contact
  Shadows: Point Lights (now a plain on/off switch).

## 1.5.4

### Changed
- **Ambient Occlusion menu**: only the settings of the selected mode are shown (Vanilla, GT-VBAO or
  CORTAO) instead of greyed out ones; Smooth Terminator only shows with Proxima.
- **GT-VBAO and CORTAO keep their own values** for Quality, Strength, Radius and the Sky Occlusion
  settings: switching modes brings back each mode's own settings. Your current values stay with
  CORTAO; GT-VBAO starts with the defaults, its Quality now defaults to Medium (Ultra costs a lot more).
- **Menu**: Bloom has its own section; Contact Shadows: Point Lights is shown in Simple mode; the AO
  Debug View comes before the Log Shadow Cascades button.

## 1.5.3

### Fixed
- **Sky Occlusion** no longer darkens lamps: the game's point, spot and area lights also read the
  AO, so the sky occlusion (meant for the ambient light only) dimmed them too, very visibly with
  GT-VBAO at high strength. The lights now get the AO without the sky occlusion. While Sky Occlusion
  is on, the mod's light shaders are always used (with Lambert they look like vanilla).
- **Sky Occlusion**: surfaces facing down (ceilings, undersides of arches) under cover no longer stay
  brighter than everything around them. The light they get from below comes from the ground, which
  only reflects the sky it gets itself, so it is now reduced like the sky over flat ground there.

## 1.5.2

### Fixed
- **ReShade Before UI** with HDR10 output: effects whose settings depend on the color space (e.g.
  Lilium's HDR shaders) failed to compile ("effect permutation defines different uniform
  variables"), and the others got the image in the wrong encoding. The effects now render on the
  swap chain's back buffer, the same as at the end of the frame.

## 1.5.1

### Changed
- **Film Grain** goes up to 200 (twice the previous maximum strength).

### Fixed
- **ReShade Before UI**: the effects got the game's image in its internal encoding (gamma 2.2,
  relative to UI white) instead of the swap chain's (scRGB, or PQ with HDR10 output), so HDR aware
  effects saw wrong brightness (HDR analysis showed about a quarter of the real peak, lifted
  blacks) and presets looked weaker than at the end of the frame. The image is now converted to the
  swap chain's encoding for the effects and back afterwards, limited to the peak brightness like
  the final output.

## 1.5.0

### Changed
- **Sky Occlusion** follows the surface normal: walls, cliffs and pillars are no longer darkened by
  their own building or rock (only the sky in front of a surface counts), and occluders within the
  screen space AO's radius are left to CORTAO / GT-VBAO, so close cover isn't darkened twice.
- **Sky Occlusion with CORTAO** is now part of CORTAO itself instead of a second layer on top: each of
  CORTAO's rays the screen space leaves open is tested against the horizons of the height maps, so
  both share one result (nothing counted twice), low horizons count down to the horizontal, and the
  AO's denoisers smooth the sky occlusion too. Only the sky above the horizontal is occluded (below
  it the game's ambient is ground bounce). GT-VBAO keeps the previous sky occlusion.
- **Slope Compensation** (CORTAO) defaults to 1.0 (off) instead of 3.0: at 3.0 distant foliage turned
  almost black and walls below ledges much too dark; 1.0 is close to GT-VBAO.

### Added
- **Sky Occlusion Quality** (Advanced): Performance searches less per frame (GT-VBAO: 4 directions
  instead of 8; CORTAO: 4 steps per direction instead of 6); the search rotates every frame and the
  AO's temporal pass averages it.

## 1.4.0

### Added
- **Sky Occlusion** (Ambient Occlusion, default 0 = off): large scale AO. Darkens the
  ambient light under roofs, trees and overhangs, between buildings and below cliffs, also where
  screen space AO can't see the cover (off screen, far away). The game's sun shadow maps are turned
  into two top down height maps (fine near the camera, coarse for the whole range); each pixel looks
  for the horizon around it, at half resolution, and it fades out towards the edge of the range.
  Sky Occlusion Range (Advanced, 8-1024 m, default 256 m) sets how far; the game's shadow distance
  is the useful limit ("Log Shadow Cascades" writes it to reshade.log). Needs full resolution AO
  (CORTAO or GT-VBAO Full). Only works where the game draws sun shadows: no effect in caves and
  some areas without open sky (e.g. dense forests). Its height maps (about 43 MB of VRAM) only
  exist while it is on.
- **ReShade Before UI** (Effects, default off): renders the ReShade effects onto the game image
  before the UI is drawn, after the game's upscaling (DLSS) and before its vignette. Works with the
  game's vignette option on or off. Where no game image is drawn (loading screens) they run at the
  end of the frame as before.
- **Remove Cutscene Letterbox** (Effects, default off): no black bars at the sides of cutscenes on
  displays wider than 16:9, without Dalamud (so it also works right after a game patch).

### Fixed
- AO Debug View showed nothing in areas where the game skips its color grading pass (housing, gpose,
  some open world zones). It is now drawn in the tone map pass, which always runs.
- Two sun variants without shadow map had no diffuse BRDF and no contact shadows: the underwater one
  without fake specular lights (`0x7236DD8D`) wasn't replaced at all, and the plain one
  (`0x7C37C5A0`) was treated as a point light, using a light position it doesn't have; the point
  lights drawn after it also lost their BRDF input.
- Full res AO: after switching it on, a resize or a loading screen the temporal pass could blend in
  stale or undefined history for a few frames.
- Final pass resources: a failed (re)creation could leave destroyed handles behind.

## 1.3.0

### Added
- **Bloom Type: Pyramid** (Effects, default Vanilla): the game's bright pass and merge stay, the two
  blur levels in between are replaced by a six level pyramid (13 tap downsample, tent upsample,
  after Jimenez, Call of Duty: Advanced Warfare). Same strength as the game's bloom, wider and
  smoother glow. Bloom Radius sets how far it spreads.
- **Settings Mode** (Simple / Advanced, top of the menu): Simple shows the main settings only, the
  fine tuning sliders (bloom shape, AO and contact shadow details, white point, LUT, hue shift…)
  appear in Advanced. Hidden sliders keep their values.
- Diffuse BRDF and contact shadows for the sun variants without a directional shadow map (6 more,
  also underwater), wrapped like the point lights.
- Bloom Radius goes up to 200 (Pyramid and Vanilla).

### Fixed
- EON / Proxima / Hammon on point lights: ghostly shapes in the light where the sun runs through a
  variant the mod doesn't replace (e.g. forests at night). The lights read stale G-buffer views
  from an earlier scene; every sun variant now captures them, and they are dropped each frame.
- Point lights: 828 more light variants are covered (diffuse BRDF, contact shadows). 3Dmigoto
  could not decompile them, they are now translated from their disassembly
  (scripts/asm_to_hlsl.py). Before, contact shadows popped in when the camera moved into a light's
  volume (the game switches to a covered variant there), e.g. many lamps in forests at night.
- Hammon BRDF: the 1.2.1 cap of its rough term was off. Below the cap the term fell back towards
  1x instead of staying at 2x, so very rough surfaces lit at low angles were slightly too dark.
- Point lights could read the bloom or motion blur textures as material G-buffers when the sun
  pass had not captured them yet (first frame, some scenes).
- AO Strength 0 left black specks on fully occluded pixels.
- NaN guards: negative HDR values in the bloom bright pass, motion blur on static pixels.
- CORTAO: back facing normals (two sided foliage) could divide by zero in its normal encoding.
- Motion blur no longer reuses last frame's velocity/depth when the game's AO pass doesn't run.

## 1.2.1

### Fixed
- Full res AO (CORTAO, GT-VBAO Full): with the character window open, the character preview's
  depth ended up under the world's AO (a huge dark silhouette over the scene).
- Hammon BRDF: bright and dark streaks on ground and plants, mostly at low sun angles. One of its
  terms grows up to 6x where the normal is almost perpendicular to the half vector, the game's
  detailed normal maps made that jump from pixel to pixel. Now capped at 2x.
- Diffuse BRDF: pixels whose normal faces away from the camera (two sided foliage) fade to the
  vanilla lighting, the view dependent models have no answer for them.

## 1.2.0

### Added
- **Motion blur**: per pixel (camera and objects) from the game's motion vectors, with a shutter
  speed (1/x s, independent of the frame rate) and quality setting. Applied in HDR before the UI.
  Off by default. Needs the game's ambient occlusion enabled (the motion vectors are taken from it).
- **Hue Shift** (Color Grading, default 100 = vanilla look): the game clips every color channel, which turns bright
  saturated lights towards their strongest channels (purple neon becomes pink). 0 keeps the light's
  own color in HDR, 100 takes the vanilla hue, brightness stays HDR either way. Where the clip
  went white the shift fades out, so bright cores keep their color instead of turning grey.

### Fixed
- Film grain showed a diagonal stripe pattern (its noise hash got pixel positions instead of
  texture coordinates, sin() loses precision there, mostly visible on AMD).
- Diffuse BRDF and contact shadows underwater: the game draws the underwater sun with a second
  permutation (0x6A2EEAD2) of the underwater shader, which is now replaced too.
- The sun shader comes in variants with 1, 2 or 3 fake specular lights (character rim lights).
  The two variants with 2 lights (0xEEB01C17, underwater 0x71EEC21F) are now replaced as well,
  and the underwater variant with 3 lights (0x6A2EEAD2) no longer drops lights 2 and 3.

## 1.1.1

### Fixed
- Hammon BRDF used V.H instead of L.V for its facing term, so rough surfaces were too bright
  with light from the side or behind. Hammon is the default, so the default look changes slightly.
- Contact shadows and the material G-buffer capture are added to the other four sun variants
  (semi transparent layer, fake specular, underwater). Underwater contact shadows don't show up
  yet, see known issues.
- Point lights fall back to vanilla if the material G-buffers weren't captured yet.
- SDR display detection (brightness) also works with HDR10 output.
- Contact shadow noise changes every frame, so TAA can smooth it.

### Performance
- No contact shadow ray march for sun pixels that are already in shadow, and no BRDF / contact
  shadow work for unlit point light pixels.

### Other
- Full res AO samples the motion vectors at the pixel center, and small robustness fixes.

### Known issues
- No contact shadows underwater yet (being investigated).

## 1.1.0

### Added
- SDR displays are detected automatically (Windows HDR off, also when toggled while the game runs):
  peak, game and UI brightness are fixed at 80 nits and the output is corrected for the sRGB
  encoding of the Windows compositor, so shadows match vanilla SDR.

## 1.0.1

### Fixed
- Game Brightness had no effect (and UI Brightness scaled the game too) where the game skips its
  color grading pass, e.g. in housing interiors and gpose. Game brightness and film grain are now
  applied in the tone map pass, which always runs.
- Full resolution AO: textures the game stops using as its AO output are no longer redirected
  (guards against rare AO stutter after zone changes when the game reuses pooled textures).

### Performance
- Contact shadows: the step count follows the ray's length on screen (fewer steps for distant
  pixels, mostly helps scenes with many overlapping lights), and the ray is marched directly in
  clip space with a cheaper depth reconstruction.
- Full resolution AO: only the active mode's depth pyramid is allocated (saves ~25 MB at 3440x1440,
  ~45 MB at 4K).

### Other
- Point light shaders are generated by `scripts/generate_point_lights.py`, so they can be
  regenerated from a new shader dump after a game patch.
- Constant buffer struct padded to a multiple of 16 bytes.

## 1.0.0

First release of the modernized FFXIV mod. Install: put `renodx-ffxiv.addon64` next to ReShade
(addon support required) and replace any older `renodx-ffxiv.addon64`.

> **Settings were renamed and reorganized.** Old values are not carried over, check your settings
> after updating.

### Output and tone mapping
- **New output path**: scRGB (default) upgrades the back buffer to FP16 and converts on present,
  after Dalamud has drawn, so plugin windows get the same brightness as the game UI.
  HDR10 (PQ, BT.2020) now uses the swap chain proxy. Changing the output needs a game restart.
- **PsychoV** tone mapper replaces DICE (Vanilla / None / PsychoV).
- **White Point** setting: US Modern (D65) or JPN Modern (D93), applied at the output for game and UI.
- Color grading: **LUT Strength** for the game's grading LUT and filters, **Black Floor Offset** for
  the black lift of the game's color filter (never goes negative). Contrast now uses PsychoV's cone
  response (50 = vanilla). Removed: Blowout, Hue Correction, Gamut Expansion, DICE Shoulder Start.

### Effects
- **Bloom** controls: strength (0 = off), saturation, threshold and knee, in addition to the
  existing radius. Works on the game's own bloom passes.
- **Film Grain**: RenoDX perceptual film grain on the game image only (UI stays clean).

### Lighting and ambient occlusion
- **Full resolution ambient occlusion**: GT-VBAO at full resolution with a depth pyramid, as an
  alternative to the game's half resolution AO.
- **CORTAO** as a third AO option (quality Low/Medium/High/Ultra), with Backface Boost and Slope
  Compensation controls. Default: CORTAO, Full, Ultra.
- **Diffuse BRDF** for the sun and all light pre-pass lights (point, spot, area):
  Lambert (vanilla), EON, Proxima (Callisto Protocol, with Smooth Terminator) and Hammon.
  Default: Hammon.
- **Screen space contact shadows** for the sun and for point, spot and area lights: short shadows
  for details the shadow maps miss (feet, furniture, stones, folds of clothing). Controls for length,
  thickness, strength (default 50) and a separate toggle for point lights.

### Other
- AO temporal filter ported so the new AO paths keep the game's temporal stability.
- "Off" preset also turns off the new AO, BRDF and contact shadow features.

### Known issues
- HDR10 output: Dalamud plugin windows look wrong, use scRGB if you use Dalamud.
- Contact shadows are screen space: objects outside the screen don't cast them.
- Point light contact shadows cost more where many lights overlap; turn off
  "Contact Shadows: Point Lights" if a scene drops too much.

### Credits
CORTAO by Daniel Isheden (MIT). EON BRDF by Portsmouth, Kutz, Hill. Hammon BRDF after Earl Hammon Jr.
Proxima BRDF after Jimenez et al., port by ElSuicio (MIT). GT-VBAO after Therrien et al. and Mirko Salm.
Contact shadows inspired by Bend Studio (Days Gone), own implementation.
Motion blur after McGuire et al. (2012), inspired by ReBlur (4lex4nder), own implementation.
Bloom controls based on work by jann-hann. PsychoV by ShortFuse.
