// Cutscenes: for each blur strength, whether the picture has something clearly sharper (dof_share.hlsli).
#include "./dof_common.hlsli"
#define DOF_FOCUS_OUTPUT
#include "./dof_share.hlsli"

Texture2D<float4> t_color : register(t20);  // dof_prefilter
RWTexture2D<float> u_output : register(u0);

static const uint THREADS = 32u;
static const uint SAMPLES = 4u;    // per thread and axis
static const float UNIT = 256.f;   // a sample's weight, shared by the two closest strengths

groupshared uint g_weights[DOF_FOCUS_SIZE];

[numthreads(THREADS, THREADS, 1)]
void main(uint2 thread : SV_GroupThreadID, uint index : SV_GroupIndex) {
  if (index < DOF_FOCUS_SIZE) {
    g_weights[index] = 0u;
  }
  GroupMemoryBarrierWithGroupSync();

  const float2 scale = float2((DOF_SIZE + 1u) / 2u) / (THREADS * SAMPLES);
  for (uint i = 0u; i < SAMPLES * SAMPLES; ++i) {
    const uint2 cell = thread * SAMPLES + uint2(i % SAMPLES, i / SAMPLES);
    // Every row shifted by the golden ratio: an upright edge moving through the picture crosses them one by one.
    const float coc = t_color.Load(uint3((cell + float2(frac(cell.y * 0.618034f), 0.5f)) * scale, 0u)).a;
    const float strength = saturate(abs(coc) / max((coc < 0.f ? DOF_NEAR_RADIUS : DOF_FAR_RADIUS), 0.0001f));
    const float bin = strength * (DOF_FOCUS_SIZE - 1u);
    const uint first = (uint)bin;
    const uint second_weight = (uint)((bin - first) * UNIT);
    InterlockedAdd(g_weights[first], (uint)UNIT - second_weight);
    InterlockedAdd(g_weights[min(first + 1u, DOF_FOCUS_SIZE - 1u)], second_weight);
  }
  GroupMemoryBarrierWithGroupSync();

  if (index < DOF_FOCUS_SIZE) {
    const float strength = (float)index / (DOF_FOCUS_SIZE - 1u);
    float replaced = smoothstep(0.25f, 0.6f, strength);
    uint sharper = 0u;
    for (uint bin = 0u; bin < index; ++bin) {
      sharper += g_weights[bin];
      // Soft in both: what is sharp leaves the picture, the strength changes with the distance.
      const float area = sharper / (UNIT * THREADS * THREADS * SAMPLES * SAMPLES);
      replaced = max(replaced, smoothstep(0.005f, 0.04f, area)
                               * smoothstep(0.04f, 0.16f, strength - (float)bin / (DOF_FOCUS_SIZE - 1u)));
    }
    u_output[uint2(index, 0u)] = replaced;
  }
}
