# RenoDX for Final Fantasy XIV

An HDR mod for Final Fantasy XIV (DirectX 11) built on [RenoDX](https://github.com/clshortfuse/renodx).
It replaces the game's SDR output with real HDR and adds modern rendering features: better ambient
occlusion (including large scale sky occlusion), physically based diffuse lighting, contact shadows,
a new bloom, motion blur and more. Everything is set in the ReShade overlay, on the RenoDX tab.

Downloads: [Releases](https://github.com/ELITExTB/renodx/releases) (tags `ffxiv-v*`).
What changed in each version: [CHANGELOG.md](CHANGELOG.md).

## Installation

1. Install [ReShade](https://reshade.me) **with full add-on support** for `ffxiv_dx11.exe`.
2. Put `renodx-ffxiv.addon64` into the game folder next to `ffxiv_dx11.exe` (replace any older
   `renodx-ffxiv.addon64`). Since 1.16.0 three shader packs belong to it: put `ffxiv-materials.pak`,
   `ffxiv-point-lights.pak` and `ffxiv-parallax.pak` from the same release into a folder `renodx` next to
   it. Without them Sky Occlusion, the mod's lamp shading and other settings marked below don't work. The **Info** page
   shows whether they are loaded.
3. Turn on HDR in Windows. On an SDR display (Windows HDR off) the mod detects it and runs at fixed
   80 nits.
4. In the game's graphics settings, turn on **ambient occlusion** (any setting): the mod's AO and
   the motion blur take their inputs from the game's AO passes.
5. Open the ReShade overlay (Home key) and go to the RenoDX tab. The tabs on the left switch between
   the topics (Image, Lights, Bloom, ...), the search field finds a setting by name (in the Simple
   mode only those it shows). The window can be made narrow, so the game stays visible next to it.
   For bug reports, the **Info** page has a "Copy all" button with your setup.
   The first time, the **Info** page asks whether the mod may check for updates (off unless you
   say yes). If you do, it asks GitHub once per game start whether a newer release exists, and a
   green dot on the Info button links to it. Nothing else is sent; you can switch it off there.
   The game starts on preset 1; turn on **Remember Last Preset** (Info page) to keep the last one.
   **Preset Hotkeys** (Info page) switch presets without the overlay: click, then press a key
   (Ctrl, Shift, Alt allowed). The game sees the key too, so prefer combinations like Ctrl + F1.

**Settings Mode** at the top switches between *Simple* (the main settings) and *Advanced* (all
fine tuning sliders, marked *Advanced* below). Hidden sliders keep their values.

At first only the HDR tone mapping (PsychoV) is on, every other effect is off or vanilla. Two buttons under
Options (Info page) set the active preset at once:
- **Author's Choice**: the look the mod's author plays with, nearly everything on. Costs much more GPU time,
  adjust the quality settings to your GPU afterwards. Peak, game and UI brightness, output, the letterbox, ReShade
  Before UI and the options on the Info page stay as they are.
- **Reset All**: back to the defaults, brightness too.

Works with Dalamud (use scRGB output, see below), DLSS through OptiScaler and gpose.

## Features and settings

### Tone mapping

| Setting | Default | What it does |
|---|---|---|
| Tone Mapper | PsychoV | *Vanilla* (the game's own tone mapping), *None* (no tone mapping), *PsychoV* (ShortFuse's perceptual HDR tone mapper), *RenoDRT* (RenoDX's display rendering transform, with the extra options below) or *Prism* (Jon's tone mapper, Prism 1.1.1, with 3-matrix midpoint attenuation and its own grading controls below). Each tone mapper keeps its own grading settings. |
| Peak Brightness | 1000 nits | Brightest white your display can show. Set it to your display's peak. |
| Game Brightness | 203 nits | Brightness of 100% white in the game image. |
| UI Brightness | 203 nits | Brightness of the UI and HUD (also Dalamud windows with scRGB output). |
| White Point *(Advanced)* | US Modern (D65) | D65, or JPN Modern (D93) for the cooler Japanese TV look. Affects game and UI. |
| RenoDRT Curve *(Advanced, RenoDRT)* | Reinhard | Highlight roll off: *Reinhard* (classic, gradual) or *Neutwo* (stays closer to the untouched image until the highlights). |
| Scaling *(Advanced, RenoDRT)* | Luminance | *Luminance* scales colors consistently, *Per Channel* saturates and blows out sooner, *Max Channel* scales by the brightest channel. |
| Working Color Space *(Advanced, RenoDRT)* | BT709 | Color space RenoDRT tone maps in (BT709, BT2020, AP1). |
| Hue Processor *(Advanced, RenoDRT)* | OKLab | Color model for hue correction, saturation and blowout (OKLab, ICtCp, darkTable UCS). |
| Hue Correction *(Advanced, RenoDRT)* | 100 | How much RenoDRT keeps the hue of its input (Hue Shift comes after it). |
| White Clip *(Advanced, RenoDRT, Prism)* | 100 | Scene brightness (relative to game white) that reaches peak brightness. |
| Prism Primaries *(Prism)* | BT.2020 | Prism's working primaries: BT.2020 (neutral), High Integration, Prism Default (Prism 1.1.1's), or Custom 1 / 2 pasted from Jon's [Prism Primary Tool](https://oopydoopy.github.io/Prism-Primary-Tool/) (Copy HLSL, supports v1.1 3-matrix attenuation and v1.0 pastes). *Apply the tool's grading* (shown after a paste) sets Prism's sliders to the tool's values too. *Save Scene EXR* saves the game's image to load it in the tool. |
| Attenuation *(Prism)* | 0.50 | Prism 1.1 highlight chroma attenuation (interpolates between low, mid and high inset matrices; 0.50 = authored midpoint, lower keeps saturated highlights, higher desaturates towards white). |
| Shoulder / Compression *(Advanced, Prism)* | Reinhard / 1.50 | Prism's highlight shoulder: C∞ Reinhard (smoother gradients) or C∞ rolloff (keeps more brightness, Compression sets its strength). |
| Input Gamut *(Advanced, Prism)* | BT.709 | Pulls colors outside this gamut towards gray before Prism (Off, CIE Locus, BT.709, Display P3, BT.2020). |
| Output Gamut *(Advanced, Prism)* | Auto | The gamut Prism keeps colors in: Auto (Display P3 in HDR, BT.709 in SDR), BT.709, Display P3, BT.2020 or Off. |
| Gamut Expansion Guard *(Advanced, Prism)* | On | Blends towards a luminance only adjustment where the grading would push colors out of the gamut. |
| Clamp Color Space / Clamp Peak *(Advanced, RenoDRT)* | None / BT709 | Removes colors outside a color space / limits each channel to peak brightness after RenoDRT. |

On an SDR display (Windows HDR off, also when toggled while the game runs) peak, game and UI
brightness are fixed at 80 nits and the output matches vanilla SDR.

### Color grading

| Setting | Default | What it does |
|---|---|---|
| Exposure | 1.00 | Overall exposure. |
| Highlights / Shadows *(PsychoV, RenoDRT)* | 50 | Brightens or darkens highlights and shadows (50 = neutral). |
| Contrast *(PsychoV, RenoDRT)* | 50 | 50 = neutral (PsychoV: cone response, 50 = vanilla contrast). |
| Saturation *(PsychoV, RenoDRT)* | 50 | 50 = neutral. |
| Midtones *(Advanced, PsychoV)* | 50 | Contrast around mid gray (50 = neutral). |
| Flare *(Advanced, PsychoV)* | 0 | Deepens the darkest shadows, mid gray stays. |
| Cone Bleach *(Advanced, PsychoV)* | 0 | Very bright colors shift like for a dazzled eye. |
| Highlight Saturation / Blowout / Flare *(RenoDRT)* | 50 / 0 / 0 | Color in highlights (50 = neutral) / desaturates very bright highlights towards white / deepens the darkest shadows. |
| Prism's grading *(Prism)* | 1 = neutral | In Jon's units, as in his tool: Highlight Intensity, Contrast, Shadow Brightness, Deep Shadow, Saturation, Highlight Saturation; *Advanced:* Highlight Definition, Contrast Function (POW / Anchored), Shadow Softness, Anchor In / Out (0.18). Saturation is gamut aware. |
| LUT Strength *(Advanced, per tone mapper)* | 100 | Strength of the game's color grading LUT and color filters. |
| Black Floor Offset *(Advanced, per tone mapper)* | -0.020 | The game lifts the blacks of darker scenes by about 0.02; -0.02 removes that. Never goes negative. |
| Hue Shift *(Advanced, per tone mapper)* | 100 | The game clips each color channel, so bright colors shift hue (purple neon turns pink). Hue Shift brings that look to HDR. PsychoV shifts only the hue, before its tone curve and at the same brightness. RenoDRT and Prism take hue and saturation of the clipped color after the tone mapper (*Hue Shift White* and *Hue Shift Brightness* adjust that). 0 keeps the light's own hue. |

### Effects

| Setting | Default | What it does |
|---|---|---|
| Vignette | 100 | Strength of the game's vignette, if it is on in the game options. |
| Sharpening | 0 | AMD FidelityFX RCAS after the upscaler (DLSS / FSR), before the film grain and the UI. 0 = off. Don't combine it with the upscaler's own sharpening (e.g. OptiScaler). |
| Film Grain | 0 | RenoDX perceptual film grain (0–100), on the game image only (UI stays clean), after DLSS / FSR and after ReShade Before UI's effects. |
| Remove Cutscene Letterbox | Off | Removes the black bars at the sides of cutscenes on displays wider than 16:9, without Dalamud (works right after game patches). The shots are framed for 16:9, so the sides can show unfinished scenery. |
| ReShade Before UI | Off | Runs your ReShade effects on the game image before the UI is drawn (after DLSS, works with the game's vignette on or off). Loading screens fall back to the end of the frame. |

### Bloom

| Setting | Default | What it does |
|---|---|---|
| Bloom | 100 | Strength of the game's bloom (0 = off). |
| Bloom Type | Vanilla | *Vanilla*: the game's two blur levels. *Pyramid*: six levels, a wider and smoother glow (after Jimenez, Call of Duty: Advanced Warfare). *Glare*: a tight core, a long faint veil and six rayed stars on very bright lights. *Convolution*: like Glare, but the stars are convolved by FFT: smooth rays and a faint colored ring (a bit more GPU time). Each type keeps its own settings. |
| Glare *(Glare, Convolution)* | 50 | Strength of the stars (0 = only the glow). |
| Glare Length *(Glare, Convolution)* | 100 | Length of the star rays. |
| Bloom Saturation *(Advanced)* | 50 | Color push of the bloom (50 = vanilla). |
| Bloom Threshold Lift *(Advanced)* | 0.00 | Raises the bloom threshold so mid-bright surfaces stop glowing. |
| Bloom Knee *(Advanced)* | 0.00 | Soft transition around the threshold. |
| Bloom Radius *(Advanced)* | 100 | How far the glow spreads (up to 200). |

### Fog

Changes the game's distance and height fog on terrain, buildings and characters. Water, glass and
effects fog themselves and keep the vanilla fog, so strong changes can show a difference there
(e.g. a distant lake against its shore).

| Setting | Default | What it does |
|---|---|---|
| Fog Strength | 100 | Opacity of the fog (100 = vanilla, 0 = no fog). |
| Fog Hue Preservation | 0 | Fogged surfaces keep their own hue and part of their saturation instead of taking the fog's tint; the brightness stays the vanilla fog's. 0 = vanilla. The sky keeps the vanilla fog. |

### Depth of field

How cutscenes and the group pose blur what is out of focus. Needs the game's depth of field (graphics
settings, or the group pose's own setting).

| Setting | Default | What it does |
|---|---|---|
| Depth of Field | Vanilla | *Vanilla*: the game's blur. *Bokeh*: discs like a lens, in HDR: lamps and the sun keep their light and become bright discs (after Jimenez, Call of Duty: Advanced Warfare, own implementation). |
| Bokeh Size *(Bokeh)* | 100 | Size of the discs, 100 = as wide as the game's blur. |
| Lens Shape *(Bokeh)* | Circle | Shape of the discs, best seen on lamps. *Circle*: an ordinary lens. *Anamorphic Oval*: upright ovals like in widescreen films, half as wide as high. *Ring*: rings with a dark middle, like a mirror telephoto lens. Blurred edges look doubled. |
| Full Resolution Edges | On | Cutscenes, with *Vanilla* and *Bokeh*: decides for every pixel how blurred it is instead of for every fourth. Without it characters in front of a blurred background have jagged edges. Off = vanilla. |

### Motion blur

Per pixel motion blur (camera and objects) from the game's motion vectors, applied in HDR before
the UI. Needs the game's ambient occlusion turned on.

| Setting | Default | What it does |
|---|---|---|
| Motion Blur | Off | On / off. |
| Camera Motion Blur | 100 | Blur from turning and moving the camera (screen motion blur). 0 = only moving objects blur. |
| Object Motion Blur | 100 | Blur from the objects' own motion (characters, mounts, NPCs), on top of the camera's. |
| Shutter Speed *(Advanced)* | 1/60 s | Exposure time; lower = longer streaks. Independent of the frame rate. |
| Quality *(Advanced)* | Medium | Samples per pixel: Low 8, Medium 12, High 16, Ultra 24. |

### Ambient occlusion

Needs the game's ambient occlusion turned on. The menu shows only the settings of the selected mode;
GT-VBAO and CORTAO keep their own values for Quality, Strength, Radius and the Sky Occlusion settings;
Vanilla keeps its own Resolution and Sky Occlusion settings (strength, radius and quality stay the game's).

| Setting | Default | What it does |
|---|---|---|
| Ambient Occlusion | Vanilla | *Vanilla*: the game's XeGTAO (at Full resolution the same algorithm in the mod's own passes). *GT-VBAO*: visibility bitmask AO, objects have a thickness so light passes behind thin ones (no dark halos). *CORTAO*: screen space ray traced AO against circular occluders (Daniel Isheden), always full resolution. |
| Resolution *(Advanced)* | Vanilla Half, GT-VBAO Full | Vanilla and GT-VBAO each keep their own. *Half*: inside the game's passes, like vanilla. *Full*: the mod's own full resolution passes (main, denoise, temporal); Vanilla Full looks a little finer than the game's AO and costs more. Falls back to Half if the game's inputs aren't found. |
| Quality | GT-VBAO Medium, CORTAO Ultra | GT-VBAO: directions x steps (Low 4x4 … Ultra 9x12). CORTAO: occluder samples per pixel (Low 8 … Ultra 24). |
| Strength | 100 | AO strength, 0–200 (with CORTAO, 100 is the physically based result). |
| Radius *(Advanced)* | 80 | Scales the game's AO radius. |
| Thickness *(Advanced)* | 20 | GT-VBAO: assumed object thickness. Lower = more light behind thin objects. |
| Backface Boost *(Advanced)* | 0 | CORTAO: enlarges occluders seen from behind (characters, under benches) for more contact shadow and less light leaking. Too high darkens stairs. |
| Slope Compensation *(Advanced)* | 1.0 | CORTAO: enlarges surfaces seen at a steep angle. Higher is more view independent but makes foliage and walls below ledges much too dark. 1 = off. |
| Multi-Bounce AO | Off | Jimenez et al. (2016) multi-bounce diffuse AO: uses each surface's color so bright and saturated corners stay lighter and richer instead of turning gray. Always covers the world; when `renodx\ffxiv-materials.pak` is installed alongside the add-on, also blends characters and objects from the game's built-in colored-AO power curve toward the Jimenez curve. Works with every AO mode. |
| Bent Normals | Off | Samples ambient light (SH probes) and bends rough cubemap reflections (scaled by roughness^2) along the average unoccluded direction from CORTAO (including sky occlusion) or GT-VBAO Full, so corners, overhangs and niches take on the color of the open light around them. Always covers the world; also covers characters and objects when `renodx\ffxiv-materials.pak` is installed. |
| Specular Occlusion | Off | Bent-normal and roughness-aware cone specular occlusion on cubemap reflections (CORTAO or GT-VBAO Full): keeps smooth reflections bright when pointing into open space and cuts cubemap light leaking in occluded corners and under overhangs. Always covers the world (SSR hits keep their own roughness-based occlusion); also covers characters and objects when `renodx\ffxiv-materials.pak` is installed. |
| Sky Occlusion | Off | Large scale AO: darkens ambient light under roofs, trees and overhangs, between buildings and below cliffs, also where screen space AO can't see the cover (off screen, far away). Built from a top down height map of everything that casts sun shadows. With CORTAO it is part of CORTAO's own ray mask (nothing is darkened twice). Needs full resolution AO (CORTAO, Vanilla Full or GT-VBAO Full), `renodx\ffxiv-point-lights.pak` (keeps local lamps reading sky-free AO `.y`), and sun shadows: no effect in caves and some areas without open sky. |
| Sky Occlusion Strength | 30 | How much it darkens the ambient light. 100 is the full physical amount, too dark in many interiors (their ambient is already authored dark). |
| Sky Occlusion Range *(Advanced)* | 256 m | How far around each pixel it looks for cover (8–1024 m). Limited by the game's shadow distance. |
| Sky Occlusion Quality *(Advanced)* | Quality | *Performance* searches less per frame (a bit more noise right after fast camera moves). |
| Debug View *(Advanced)* | Off | Shows the ambient occlusion instead of the image. |
| Log Shadow Cascades *(Advanced)* | – | Writes the extent of the game's sun shadow cascades to `reshade.log`; the last cascade shows how far Sky Occlusion Range is useful. |

### Lighting

The mod replaces the game's light shaders (sun embedded; the 1,572 local point, spot and area
lights via `renodx\ffxiv-point-lights.pak` alongside the add-on) to change their diffuse shading,
tone down artificial local specular highlights, and add contact shadows.

| Setting | Default | What it does |
|---|---|---|
| Diffuse BRDF | Lambert | *Lambert*: vanilla. *EON*: energy preserving Oren-Nayar (Portsmouth, Kutz, Hill 2024), flatter rough surfaces, more back scattering. *Proxima*: the diffuse model of The Callisto Protocol (Jimenez et al. 2023), softer light-shadow transition. *Hammon*: GGX + Smith matched diffuse (Hammon 2017), the counterpart to the game's specular, with multi scattering. |
| Lights Off (Debug) *(Advanced)* | Off | Removes the diffuse sun and point lights, to check that the replaced light shaders run. |
| Smooth Terminator *(Advanced)* | 100 | Proxima: softens the hard edge where light turns into self shadow. |
| Point Light Specular | 100 | Specular highlight intensity of local point, spot and area lights (100 = vanilla, 0 = off). Lowers artificial glossy blobs on non-metallic world surfaces so real SSR reflections come through cleanly, while keeping diffuse lighting, shadows, sun specular, characters/monsters, semi-transparent draws and metallic surfaces protected (metallic protection scales linearly with metallic; full at 1). |
| Specular Scope | Floors | Which non-metallic world surfaces Point Light Specular affects: *Floors* (upward-facing surfaces, including horizontal furniture tops; vertical walls and sides keep their shine), *Smooth World* (surfaces within the stored SSR Max Roughness cutoff, including wet surfaces; applies even while SSR is off), or *World (Non-Metallic)* (all non-metallic world surfaces). |

### Contact shadows

| Setting | Default | What it does |
|---|---|---|
| Contact Shadows | Off | Short screen space shadows of details the shadow maps miss (feet, furniture, stones, folds of clothing). |
| Length *(Advanced)* | 0.50 | Length in yalms. |
| Thickness *(Advanced)* | 0.20 | Assumed object thickness. Lower = thin objects (grass, fences) cast less false shadow. |
| Strength *(Advanced)* | 50 | Strength of the contact shadows. |
| Point Lights | On | Also for lamps, torches, spot and area lights (interiors, night). Costs more where many lights overlap. |
| Shadow Mask (Debug) *(Advanced)* | Off | Shows the contact shadow mask of those lights instead of their light. |

### Light shafts

Sun and moon light up the air and shine in shafts between trees and buildings, most when you look towards
them. Uses the sun shadows in the air that the game computes but never shows.

| Setting | Default | What it does |
|---|---|---|
| Light Shafts | 0 | Strength of the light in the air. 0 = off (vanilla), 100 = a good start, up to 200. Without anything that casts shadows it looks like a light haze. |
| Light Shafts Debug View *(Advanced)* | Off | Shows only the light of the shafts, over black, and writes their reach, the light and the fog to `ReShade.log` each time it is turned on. |

### Parallax mapping

The game gives many floors and walls a relief (parallax occlusion mapping: stones, joints, planks).
With `renodx\ffxiv-parallax.pak` alongside the add-on the mod can trace it more precisely and let
the sun cast shadows inside it. Without the pack the relief stays vanilla.

| Setting | Default | What it does |
|---|---|---|
| Improved Parallax | Off | Finer steps with a refined hit (less smearing at flat angles), and the relief fades out further away. |
| Depth | 100 | Depth of the relief with Improved Parallax (100 = vanilla). High values can distort at flat angles. |
| Self Shadows | Off | Sun and moon shadows of the raised parts onto the relief around them. Works with the vanilla and the improved relief. |
| Shadow Strength | 100 | Strength of these shadows. |

### Global illumination

Screen space bounce light: lit surfaces light their surroundings in their own color (a sunlit wall
brightens the ground in front of it, a red carpet tints the walls next to it). It reuses the previous
frame's image as the light source and only sees what is on screen. Off by default.

| Setting | Default | What it does |
|---|---|---|
| Global Illumination | Off | Adds the bounce light to the game's light buffer, so every surface gets it in its own color. |
| Strength | 200 | Brightness of the bounce light, up to 500. 100 = physically scaled, which is subtle (the game's ambient light is strong and most surfaces are dark). |
| Radius | 4.0 m | How far light bounces. Larger costs more and gets noisier. |
| Quality | Medium | Directions and steps per pixel and frame (Low 1 x 6, Medium 1 x 10, High 2 x 12); the directions change every frame and are averaged over time. |
| Debug View *(Advanced)* | Off | Shows only the bounce light on screen, 4x brightened (black = none). In the image it is multiplied by the surface color. |

### Screen space reflections

Glossy floors, wet stone and metal reflect what is actually on screen (people, pillars, neon signs)
instead of the game's baked environment map, which stays wherever a ray finds nothing (off screen,
behind objects, the sky). One ray per 2x2 pixels, spread by the surface's roughness (a rough
floor reflects blurry, a polished one sharp), combined with its neighbors, averaged over frames and
blurred by roughness; it reuses the previous frame's image. Rays jump over empty screen areas
through a depth pyramid (Hi-Z), so long reflections across big floors stay cheap. It replaces the game's own Real-time Reflections on
the world (both together would reflect twice). The world's surfaces only: characters, water and
glass keep their own reflections. Off by default.

| Setting | Default | What it does |
|---|---|---|
| Screen Space Reflections | Off | Replaces the environment map reflection of the world where a ray hits something on screen. |
| Strength | 100 | How much of the environment map reflection is replaced at a hit. |
| Quality | Medium | Search limit per ray: Low 48, Medium 96, High 160. Rays skip empty screen areas in big jumps (Hi-Z), so most end long before the limit; higher mostly helps far hits in busy scenes. |
| Max Roughness | 65 | Rougher surfaces keep the environment map. Lower = only mirror like and wet surfaces, cheaper. |
| Debug View *(Advanced)* | Off | Reflection: only the screen space reflection on the world (black = no hit). Reprojection, Raw Trace, Resolved, History: the stages of the reflection, for troubleshooting (tooltip). |

### Water

The game's own water reflections, improved. Needs Real-time Reflections in the game's settings, not Screen Space
Reflections.

| Setting | Default | What it does |
|---|---|---|
| Water Reflections | Off | Better hits for the game's own water reflections, so ships, rocks and buildings show in the water. Off = vanilla. |
| Water Sharpness | 75 | How sharp the water reflections are. 0 = vanilla, mostly a blurred copy. |
| Water Full Resolution | On | Traces the water reflections for every pixel instead of every fourth: finer edges, waves and stars, for more GPU time with much water in the picture (0.3 to 0.5 ms on an RX 7900 XTX at 3440x1440). Off = vanilla. |
| Water Waves | 50 | How much the waves bend the water reflections. 0 = vanilla, as if the water was flat. |
| Water Sky | 100 | The real sky with its clouds and stars in the water, where the reflections find nothing on screen. 0 = vanilla, a blurred environment map (it stays under roofs and in caves). Without moon and sun. In fog and blizzards the water stays vanilla. |
| Water Rain Ripples | 50 | Rings of rain drops on level water near the camera, only while it rains. Not under roofs (exact with Dry Under Cover). Needs Water Sky. 0 = vanilla, no rings. |

### Rain puddles

When it rains, puddles form on level ground, everywhere in the open world. They are smooth and a little
darker, and mirror what is on screen with Screen Space Reflections on (otherwise only the game's
environment map). While it rains, drops leave rings in them. They follow the game's own wetness, so they appear and dry up with the weather, keep
their place in the world while the camera moves, and stay away from slopes, water and covered ground.
Off by default.

| Setting | Default | What it does |
|---|---|---|
| Rain Puddles | Off | Puddles on level ground while the game's world is wet. |
| Amount | 40 | How much of the level ground is under water when it is fully wet. |
| Size | 3.0 | Size of the puddles in yalms. |
| Rain Ripples | 50 | Strength of the rings rain drops leave in the puddles, only while it rains. They replace the game's splashes there. 0 = still water with the game's splashes. |
| Dry Under Cover | On | Keeps the ground under roofs, bridges and trees dry, and rain, splashes and snow out. Needs Sky Occlusion (its height map); without it only the game's rough idea of where the sky is visible counts. |
| Debug View *(Advanced)* | Off | Wetness: the game's wetness in colors. Puddles: where they are. Under Cover: ground kept dry by a roof. Snow: where it can lie (white, grass green) and what keeps it away (red glows, yellow steep, magenta underside, blue roof, cyan water). |

### Snow cover (Experimental)

The game lets it snow, but nothing stays on the ground. With this on, snow collects on everything that faces
the sky, in patches first, and covers it within about 90 seconds; when it stops snowing, it melts as slowly.
In a zone where it already snows it lies there right away. Steep surfaces keep less, water and characters
none. Surface only: no real height and no footprints. Off by default.

| Setting | Default | What it does |
|---|---|---|
| Snow Cover | Off | Snow stays on the ground, grass, roofs and rocks while it snows. Sky Occlusion keeps it out from under roofs, bridges and trees; without it only the game's rough idea of where the sky is visible does. |
| Snow Amount | 80 | How much of the level ground is white in the end. 100 = a closed cover. |

### Puddles and snow

| Setting | Default | What it does |
|---|---|---|
| Follow Relief | 70 | Water and snow gather in the joints between the stones first and leave their tops for last. 0 = off. Only on floors with the game's parallax mapping, needs `renodx\ffxiv-parallax.pak`. |

### Characters

| Setting | Default | What it does |
|---|---|---|
| Reactive Pupils | Off | Pupils narrow in bright light and widen in the dark, following the game's eye adaptation (vanilla pupils never change). Works with every race, iris size and pupil shape. |
| Pupil Strength | 50 | How strongly the pupils react. |

### Performance

The Performance page shows what the mod costs, measured with GPU timestamps like ReShade's own
statistics: per pass the average and maximum GPU time per frame, its share of the GPU frame and the
CPU time of the mod's work. *Mod passes* are the mod's own work (rows of features that are off show
*off*); *game passes* include what the game draws anyway, so compare them with the feature off. Numbers update
twice a second and are only measured while the page is open. *Start recording* writes every frame
into a CSV file next to the add-on (also with the menu closed) and shows the averages when stopped.

### Display output

| Setting | Default | What it does |
|---|---|---|
| Output | scRGB | *scRGB*: FP16 output converted at present, after Dalamud has drawn, so plugin windows get the UI brightness. *HDR10*: PQ / BT.2020 through a swap chain proxy; Dalamud windows look wrong. Needs a game restart. |

## Known limitations

- Contact shadows, screen space AO, GI and reflections only see what is on screen.
- Sky Occlusion needs the game's sun shadows; it has no effect where the game draws none.
- Rain Puddles: ground and water that just came into view can still change for a moment (puddles take
  up to two seconds to settle on uneven ground, on water one can flash for a frame).
- Light Shafts need the game's sun shadows and only come from the sun and moon, not from lamps. Hair, glass and
  effects are drawn later and get none. There are none under water.
- Parallax Self Shadows only come from the sun and moon, not from lamps.
- Forward lit objects (some effects and transparent materials) don't get the new diffuse BRDF or
  contact shadows.
- HDR10 output: Dalamud plugin windows look wrong, use scRGB with Dalamud.
- Switching the game's upscaler from DLSS to FSR1 and back can leave the game rendering below native
  resolution after the next loading screen (it lowers the render resolution on its own, even with
  dynamic resolution off). This only happens after switching; a game restart fixes it. With
  OptiScaler, ticking the DRS min/max overrides (Compatibility tab) keeps it at full resolution.
- After a game patch the light shaders may need to be regenerated; until then the affected lights
  fall back to vanilla.

## Credits

RenoDX by ShortFuse. FFXIV mod by Ersh with a lot of help from Pumbo, modernized by ELITExTB.
Bloom controls based on work by jann-hann. GT-VBAO after Therrien et al. and Mirko Salm. Multi-bounce AO after Jimenez et al. (2016). Global illumination after Therrien et al. (visibility bitmask indirect lighting, 2023), own implementation.
Screen space reflections inspired by AMD FidelityFX SSSR, own implementation.
CORTAO by Daniel Isheden (MIT). EON BRDF by Portsmouth, Kutz, Hill. Hammon BRDF after Earl Hammon Jr.
Proxima BRDF after Jimenez et al. (Callisto Protocol), port by ElSuicio (MIT). Contact shadows
inspired by Bend Studio (Days Gone), own implementation. Motion blur after McGuire et al. (2012),
inspired by ReBlur (4lex4nder), own implementation. Bloom pyramid and bokeh depth of field after Jimenez (Call of Duty:
Advanced Warfare, SIGGRAPH 2014). PsychoV and RenoDRT by ShortFuse. Prism tone mapper by Jon (MIT). Hue Shift after the hue correction of Ersh's original mod. Menu search and Info page after Rat's Endfield mod (MIT). Sharpening: AMD FidelityFX RCAS (MIT).

Community: [HDR Den Discord](https://discord.gg/Z7kXxw5VDR).

## For developers

Build the `renodx-ffxiv` addon target (Windows, fxc, Shader Model 5.0); pushing a tag `ffxiv-vX.Y.Z`
builds and attaches it to the release (`.github/workflows/release-ffxiv.yml`). Technical notes, render
pipeline facts and the open list are in [HANDOVER.md](HANDOVER.md). Verify in game: the AO Debug View
(each AO mode), *Lights Off (Debug)* (the replaced light shaders run), and the toggles
above on and off.
