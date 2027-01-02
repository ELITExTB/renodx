// Cutscenes: how much of the picture the discs replace, by the game's blur strength (0..1).
// The game blends its blur over the sharp picture with the strength as the share, and in some scenes it lays a weak one
// over everything, faces too. Such a veil is blended the same way. Behind or in front of something clearly sharper
// (dof_focus), and where it's strong, the discs replace the picture like a lens.
#ifndef SRC_GAMES_FFXIV_POSTPROCESS_DOF_SHARE_HLSLI_
#define SRC_GAMES_FFXIV_POSTPROCESS_DOF_SHARE_HLSLI_

static const uint DOF_FOCUS_SIZE = 64u;

#ifndef DOF_FOCUS_OUTPUT
Texture2D<float> t_focus : register(t22);  // dof_focus

// 0 a veil, 1 a lens.
float DofReplaced(float strength) {
  const float position = strength * (DOF_FOCUS_SIZE - 1u);
  const uint first = (uint)position;
  return lerp(t_focus.Load(uint3(first, 0u, 0u)), t_focus.Load(uint3(min(first + 1u, DOF_FOCUS_SIZE - 1u), 0u, 0u)),
              position - first);
}

float DofShare(float strength) {
  return lerp(strength, 1.f, DofReplaced(strength));
}
#endif

#endif  // SRC_GAMES_FFXIV_POSTPROCESS_DOF_SHARE_HLSLI_
