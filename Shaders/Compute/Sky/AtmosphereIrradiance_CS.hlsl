// Diffuse irradiance cubemap from the sky cubemap.
//
// GPU twin of RendererMathUtility::GenerateIrradianceCubemapFromEquirect: concentrated cosine samples
// (power 2) around each texel normal, grazing samples (local z < 0.2) skipped, mean of the rest. The
// source is read from a mip of g_skyCube chosen from the sample count (lod = log2(srcFace / 32)), so a
// few samples do not alias the high-frequency sun.

#include "Compute/Sky/AtmosphereCommon.hlsli"

RWTexture2DArray<float4> g_output : register(u0);

static const uint kSampleCount = 256;
static const float kConcentrationPower = 2.0f;
static const float kMinCosine = 0.2f;

[numthreads(8, 8, 1)]
void CSMain(uint3 tid : SV_DispatchThreadID)
{
    if (tid.x >= g_size.x || tid.y >= g_size.y) {
        return;
    }

    const uint face = tid.z + g_size.w;
    const float3 n = CubemapTexelDirection(face, tid.x, tid.y, g_size.x);
    const float lod = max(log2(max(g_filter.z, 1.0f) / 32.0f), 0.0f);

    float3 acc = float3(0.0f, 0.0f, 0.0f);
    uint used = 0;
    [loop]
    for (uint i = 0; i < kSampleCount; ++i) {
        const float2 xi = Hammersley(i, kSampleCount);
        const float focused = pow(saturate(xi.x), kConcentrationPower);
        const float r = sqrt(focused);
        const float phi = 2.0f * kPi * xi.y;
        const float3 local = float3(r * cos(phi), r * sin(phi), sqrt(max(0.0f, 1.0f - focused)));
        if (local.z < kMinCosine) {
            continue;
        }
        const float3 world = ToWorldFromLocal(local, n);
        acc += g_skyCube.SampleLevel(g_linearClamp, world, lod).rgb;
        ++used;
    }

    if (used == 0u) {
        acc = g_skyCube.SampleLevel(g_linearClamp, n, lod).rgb;
    } else {
        acc *= 1.0f / float(used);
    }

    g_output[uint3(tid.x, tid.y, face)] = float4(acc, 1.0f);
}
