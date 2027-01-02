// The constants for the game's star shaders, one matrix per cube face of the water's sky (water_sky.hpp) and the
// parameters for all of them. Output: blocks of 5 rows, the last one the parameters.
#define FACE_COUNT 5         // water_sky.hpp FACES
#define ROWS_PER_BLOCK 5u    // water_sky.hpp STAR_BYTES
#define STAR_SCALE 2.f       // the reflection is softer than the screen, stars of the game's size get lost in it

cbuffer cWorldMatrix : register(b0) {
  row_major float3x3 cWorldMatrix : packoffset(c0);  // turns the stars with the time of day
}

cbuffer cWorldViewProjMatrix : register(b2) {
  row_major float4x4 cWorldViewProjMatrix : packoffset(c0);
}

cbuffer cParam : register(b3) {
  float4 cParam[5] : packoffset(c0);  // 0.xy size in clip space, 4.xy dynamic resolution of the sky they compare with
}

struct Face {
  float4 right;
  float4 down;
  float4 forward;
};

cbuffer Faces : register(b4) {
  Face faces[FACE_COUNT] : packoffset(c0);
}

RWBuffer<float4> constants : register(u0);

[numthreads(FACE_COUNT, 1, 1)]
void main(uint id : SV_DispatchThreadID) {
  const Face face = faces[id];
  const uint row = id * ROWS_PER_BLOCK;
  constants[row] = float4(mul(face.right.xyz, cWorldMatrix), 0.f);
  constants[row + 1u] = float4(-mul(face.down.xyz, cWorldMatrix), 0.f);
  constants[row + 2u] = 0.f;  // the shaders don't read it, their depth is 0
  constants[row + 3u] = float4(mul(face.forward.xyz, cWorldMatrix), 0.f);

  // A face sees 90 degrees, the game's camera less: the size by its projection, the length of the matrix' rows.
  const float2 projection = float2(length(cWorldViewProjMatrix[0].xyz), length(cWorldViewProjMatrix[1].xyz))
                            / length(cWorldViewProjMatrix[3].xyz);
  float4 parameter = cParam[id];  // as many rows as faces
  if (id == 0u) parameter.xy *= STAR_SCALE / projection;
  if (id == 4u) parameter.xy = 1.f;
  constants[FACE_COUNT * ROWS_PER_BLOCK + id] = parameter;
}
