// Mean luminance of the upper hemisphere of the sky cube (stage TD-3, exposure input).
//
// GPU replacement of SunsetSky::meanRadiance (CinemaSunsetSky.cpp): solid-angle mean of Rec.709 luminance
// over directions with y >= 0, sun disc included. Uniform sampling in solid angle (cos theta = xi.x) makes
// the plain average the solid-angle mean. Read from sky-cube mip kMeanMip (64^2 per face): a mip is a box
// average, so the mean is kept while 4096 samples no longer alias the small capped sun disc.
// One group of 256 threads, 16 samples each, tree reduction in groupshared. Output: g_output[0].x.

#include "Compute/Sky/AtmosphereCommon.hlsli"

RWStructuredBuffer<float4> g_output : register(u0);

static const uint kThreads = 256;
static const uint kSamplesPerThread = 16;
static const float kMeanMip = 4.0f;

groupshared float gs_sum[kThreads];

[numthreads(256, 1, 1)]
void CSMain(uint3 tid : SV_DispatchThreadID)
{
    const uint total = kThreads * kSamplesPerThread;
    float sum = 0.0f;
    [loop]
    for (uint i = 0; i < kSamplesPerThread; ++i) {
        const float2 xi = Hammersley(tid.x * kSamplesPerThread + i, total);
        const float cosTheta = xi.x;
        const float sinTheta = sqrt(max(0.0f, 1.0f - cosTheta * cosTheta));
        const float phi = 2.0f * kPi * xi.y;
        const float3 dir = float3(sinTheta * cos(phi), cosTheta, sinTheta * sin(phi));
        const float3 c = g_skyCube.SampleLevel(g_linearClamp, dir, kMeanMip).rgb;
        sum += dot(c, float3(0.2126f, 0.7152f, 0.0722f));
    }
    gs_sum[tid.x] = sum;
    GroupMemoryBarrierWithGroupSync();
    [unroll]
    for (uint stride = kThreads / 2; stride > 0; stride >>= 1) {
        if (tid.x < stride) {
            gs_sum[tid.x] += gs_sum[tid.x + stride];
        }
        GroupMemoryBarrierWithGroupSync();
    }
    if (tid.x == 0) {
        g_output[0] = float4(gs_sum[0] / float(total), 0.0f, 0.0f, 0.0f);
    }
}
