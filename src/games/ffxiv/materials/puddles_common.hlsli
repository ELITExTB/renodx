#ifndef SRC_GAMES_FFXIV_PUDDLES_COMMON_HLSLI_
#define SRC_GAMES_FFXIV_PUDDLES_COMMON_HLSLI_

// Maps fixed in the world (puddles.hpp keeps the same size): a cell always sits at the same texel, so
// nothing moves with the camera. The tile stored with it says which of the cells sharing the texel it is.
static const int WORLD_MAP_SIZE = 512;

int2 WorldMapTexel(int2 cell) {
  return cell & (WORLD_MAP_SIZE - 1);
}

// The cell a texel stands for around the camera.
int2 WorldMapCell(int2 texel, float2 camera, float cell_size) {
  const int2 first = int2(floor(camera / cell_size)) - WORLD_MAP_SIZE / 2;
  return first + ((texel - first) & (WORLD_MAP_SIZE - 1));
}

// Cover map (puddles_cover): the highest sun shadow caster per cell, in world height.
static const float COVER_CELL = 0.5f;  // meters: mip 2 of the sky occlusion's near map
static const uint COVER_MIP = 2u;

// Never 0: the cleared map.
uint CoverTile(int2 cell) {
  const uint2 tile = uint2(cell >> 9) & 0x7FFFu;
  return 0x80000000u | (tile.x << 15u) | tile.y;
}

// Ground map: the height of the ground at the center of each cell, as far as it was ever on screen.
// puddles_ground finds new cells, puddles_measure takes them in and measures the known ones. 4 bits number of measurements,
// 20 bits height (repeats every 512 m), 8 bits tile.
static const float GROUND_CELL = 0.4f;  // meters
static const float GROUND_STEPS = 2048.f;  // per meter
static const uint GROUND_EMPTY = 0xFFFFFFFFu;
static const uint GROUND_MAX_COUNT = 14u;  // 15: only GROUND_EMPTY

uint GroundTile(int2 cell) {
  const uint2 tile = uint2(cell >> 9) & 0xFu;
  return (tile.x << 4u) | tile.y;
}

uint EncodeGround(float height, uint count, uint tile) {
  return (count << 28u) | ((uint(int(round(height * GROUND_STEPS))) & 0xFFFFFu) << 8u) | tile;
}

// Height above (below: negative) a reference height; false: unknown.
bool DecodeGround(uint encoded, uint tile, float reference, out float height) {
  const int steps = int(encoded >> 8u) - int(round(reference * GROUND_STEPS));
  height = float((steps << 12) >> 12) / GROUND_STEPS;  // the shorter way around
  return encoded != GROUND_EMPTY && (encoded & 0xFFu) == tile;
}

// Candidates for the ground map (puddles_ground), the smallest wins: 6 bits distance of the floor (at most 62,
// so never GROUND_EMPTY), 6 bits distance to the cell's center, 20 bits height as in the ground map.
uint EncodeCandidate(float height, uint floor_distance, uint center_distance) {
  return (floor_distance << 26u) | (center_distance << 20u) | (uint(int(round(height * GROUND_STEPS))) & 0xFFFFFu);
}

// The ground map's entry for a candidate, measured once.
uint GroundFromCandidate(uint candidate, uint tile) {
  return (1u << 28u) | ((candidate & 0xFFFFFu) << 8u) | tile;
}

// Water map (puddles_water): the height of the game's water, encoded as the ground map, with the
// frame of the last measurement as the count. Water is flat, so larger cells do, and reach farther.
static const float WATER_CELL = 1.f;  // meters

// Flatness map (puddles_flatness), of the same cells: how level the ground is, 0 (dry slope) to 1.
// 23 bits flatness, 1 bit known, 8 bits tile. 0: the cleared map.
uint EncodeFlatness(float flatness, uint tile) {
  return (uint(round(flatness * 8388607.f)) << 9u) | 0x100u | tile;
}

bool DecodeFlatness(uint encoded, uint tile, out float flatness) {
  flatness = float(encoded >> 9u) / 8388607.f;
  return (encoded & 0x1FFu) == (0x100u | tile);
}

// How far a joint of the parallax relief is ahead of level ground at Follow Relief 100, in shares of the way from
// dry (bare) to all under water (snow).
static const float RELIEF_DEPTH = 0.5f;

// puddles_mask -> puddles_apply: the largest normal .xz of the ripples (8 bit snorm).
static const float RIPPLE_NORMAL = 0.5f;

// By the height per meter along world x and z.
float SlopeFlatness(float2 slope) {
  return smoothstep(0.975f, 0.998f, rsqrt(1.f + dot(slope, slope)));
}

#endif  // SRC_GAMES_FFXIV_PUDDLES_COMMON_HLSLI_
