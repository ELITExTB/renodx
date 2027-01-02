// The game's cloud shaders read their camera's view projection matrix from rows 6..9 of its constant buffer
// and nothing else of it. This writes one buffer per cube face of the water's sky (water_sky.hpp), at the
// position of the game's camera: only the GPU knows that one.
#define FACE_COUNT 5          // water_sky.hpp FACES
#define ROWS_PER_CAMERA 10u   // water_sky.hpp CAMERA_BYTES

cbuffer g_CameraParameter : register(b0) {
  float4 g_CameraParameter[6] : packoffset(c0);  // 3..5 view to world
}

struct Face {
  float4 right;
  float4 down;
  float4 forward;
};

cbuffer Faces : register(b1) {
  Face faces[FACE_COUNT] : packoffset(c0);
}

RWBuffer<float4> cameras : register(u0);

[numthreads(FACE_COUNT, 1, 1)]
void main(uint id : SV_DispatchThreadID) {
  const Face face = faces[id];
  const float3 position = float3(g_CameraParameter[3].w, g_CameraParameter[4].w, g_CameraParameter[5].w);
  const uint row = id * ROWS_PER_CAMERA + 6u;
  cameras[row] = float4(face.right.xyz, -dot(face.right.xyz, position));
  cameras[row + 1u] = float4(-face.down.xyz, dot(face.down.xyz, position));
  const float4 distance_row = float4(face.forward.xyz, -dot(face.forward.xyz, position));
  cameras[row + 2u] = distance_row * 0.5f;  // any depth between the clipping planes
  cameras[row + 3u] = distance_row;
}
