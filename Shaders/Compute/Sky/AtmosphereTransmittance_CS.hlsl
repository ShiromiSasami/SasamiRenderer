// Transmittance LUT (256x64): optical depth from (r, mu) to the top of the atmosphere.
// Bruneton 2017 section 4 parameterisation, see AtmosphereCommon.hlsli.

#include "Compute/Sky/AtmosphereCommon.hlsli"

RWTexture2D<float4> g_output : register(u0);

static const uint kStepCount = 40;

[numthreads(8, 8, 1)]
void CSMain(uint3 tid : SV_DispatchThreadID)
{
    if (tid.x >= g_size.x || tid.y >= g_size.y) {
        return;
    }

    const float2 uv = (float2(tid.xy) + 0.5f) / float2(g_size.xy);
    float r;
    float mu;
    TransmittanceUvToRMu(uv, r, mu);

    const float3 origin = float3(0.0f, r, 0.0f);
    const float3 dir = float3(sqrt(max(0.0f, 1.0f - mu * mu)), mu, 0.0f);
    const float length = max(RaySphereIntersectFar(origin, dir, kTopRadius), 0.0f);
    const float dt = length / float(kStepCount);

    float3 tau = float3(0.0f, 0.0f, 0.0f);
    [loop]
    for (uint i = 0; i < kStepCount; ++i) {
        const float t = (float(i) + 0.5f) * dt;
        const float3 p = origin + dir * t;
        const float altitude = sqrt(dot(p, p)) - kBottomRadius;
        tau += SampleMedium(altitude, g_sun.w).sigmaT * dt;
    }

    g_output[tid.xy] = float4(exp(-tau), 1.0f);
}
