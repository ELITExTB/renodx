# Changelog – RenoDX Final Fantasy XIV (modernize)

Each release takes its notes from the section matching its tag (`ffxiv-v1.0.0` -> `## 1.0.0`).

## 1.0.0

First release of the modernized FFXIV mod. Install: put `renodx-ffxiv.addon64` next to ReShade
(addon support required) and replace any older `renodx-ffxiv.addon64`.

### Added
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

### Changed
- AO temporal filter ported so the new AO paths keep the game's temporal stability.
- "Off" preset also turns off the new AO, BRDF and contact shadow features.

### Known issues
- Contact shadows are screen space: objects outside the screen don't cast them.
- Point light contact shadows cost more where many lights overlap; turn off
  "Contact Shadows: Point Lights" if a scene drops too much.

### Credits
CORTAO by Daniel Isheden (MIT). EON BRDF by Portsmouth, Kutz, Hill. Hammon BRDF after Earl Hammon Jr.
Proxima BRDF after Jimenez et al., port by ElSuicio (MIT). GT-VBAO after Therrien et al. and Mirko Salm.
Contact shadows inspired by Bend Studio (Days Gone), own implementation.
