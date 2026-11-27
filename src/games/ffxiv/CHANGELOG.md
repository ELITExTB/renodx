# Changelog – RenoDX Final Fantasy XIV (modernize)

Each release takes its notes from the section matching its tag (`ffxiv-v1.0.0` -> `## 1.0.0`).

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
Bloom controls based on work by jann-hann. PsychoV by ShortFuse.
