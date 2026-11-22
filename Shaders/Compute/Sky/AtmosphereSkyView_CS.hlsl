// Sky-view LUT (256x128): in-scattered luminance for the upper hemisphere seen from the viewer.
//
// Hillaire 2020 section 5.3. 32 quadratic-spaced steps (short steps near the viewer, as in the CPU
// reference), sun and moon each contributing single scattering plus the multiple-scattering LUT term.
// The sky scale is applied once at the end.

#include "Compute/Sky/AtmosphereCommon.hlsli"

RWTexture2D<float4> g_output : register(u0);

static const uint kStepCount = 32;

[numthreads(8, 8, 1)]
void CSMain(uint3 tid : SV_DispatchThreadID)
{
    if (tid.x >= g_size.x || tid.y >= g_size.y) {
        return;
    }

    const float2 uv = (float2(tid.xy) + 0.5f) / float2(g_size.xy);
    const float3 dir = SkyViewUvToDir(uv);
    const float viewerR = kBottomRadius + g_moonIllum.w;
    const float3 origin = float3(0.0f, viewerR, 0.0f);

    float tMax = max(RaySphereIntersectFar(origin, dir, kTopRadius), 0.0f);
    const float tGround = RaySphereIntersectNearest(origin, dir, kBottomRadius);
    if (tGround > 0.0f) {
        tMax = min(tMax, tGround);
    }

    const float3 toLight[2] = { g_sun.xyz, g_moon.xyz };
    const float3 illuminance[2] = { g_sunIllum.rgb, g_moonIllum.rgb };
    float cosTheta[2];
    float phaseR[2];
    float phaseM[2];
    bool lightActive[2];
    [unroll]
    for (uint k = 0; k < 2; ++k) {
        cosTheta[k] = dot(dir, toLight[k]);
        phaseR[k] = RayleighPhase(cosTheta[k]);
        phaseM[k] = MiePhase(cosTheta[k]);
        lightActive[k] = any(illuminance[k] > 0.0f);
    }

    float3 luminance = float3(0.0f, 0.0f, 0.0f);
    float3 throughput = float3(1.0f, 1.0f, 1.0f);
    float previousT = 0.0f;

    [loop]
    for (uint i = 0; i < kStepCount; ++i) {
        const float x = (float(i) + 1.0f) / float(kStepCount);
        const float t = tMax * x * x;
        const float dt = t - previousT;
        const float tm = 0.5f * (t + previousT);
        previousT = t;

        const float3 p = origin + dir * tm;
        const float pr = max(sqrt(dot(p, p)), kBottomRadius);
        const float3 up = p / pr;
        const MediumSample medium = SampleMedium(pr - kBottomRadius, g_sun.w);
        const float3 sigmaS = medium.sigmaSR + float3(medium.sigmaSM, medium.sigmaSM, medium.sigmaSM);

        float3 scatter = float3(0.0f, 0.0f, 0.0f);
        [unroll]
        for (uint l = 0; l < 2; ++l) {
            if (lightActive[l]) {
                const float muL = dot(up, toLight[l]);
                const float3 lightT = GetTransmittanceToTop(pr, muL) * PlanetShadow(pr, muL);
                const float3 single = medium.sigmaSR * phaseR[l] + float3(medium.sigmaSM, medium.sigmaSM, medium.sigmaSM) * phaseM[l];
                scatter += illuminance[l] * single * lightT;
                scatter += illuminance[l] * GetMultiScattering(pr, muL) * sigmaS;
            }
        }

        const float3 stepT = exp(-medium.sigmaT * dt);
        const float3 invSigmaT = 1.0f / max(medium.sigmaT, float3(1e-6f, 1e-6f, 1e-6f));
        luminance += throughput * (scatter - scatter * stepT) * invSigmaT;
        throughput *= stepT;
    }

    g_output[tid.xy] = float4(luminance * g_sunIllum.w, 1.0f);
}
