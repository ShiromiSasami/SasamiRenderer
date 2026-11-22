// Multiple-scattering LUT (32x32), Hillaire 2020 section 5.5 (eq. 5-10).
//
// For each (sun cosine, radius) it marches 64 directions over the sphere with unit sun illuminance and
// an isotropic phase function, and gathers
//   L2   = mean over directions of the single-scattered luminance (ground bounce included),
//   fms  = mean over directions of the scattered fraction,
// then stores Psi_ms = L2 / (1 - fms), the closed form of the geometric series of all higher orders.
// The 4*pi sphere weight times the isotropic phase 1/(4*pi) makes both sums plain means.

#include "Compute/Sky/AtmosphereCommon.hlsli"

RWTexture2D<float4> g_output : register(u0);

static const uint kSqrtSampleCount = 8;
static const uint kMarchSteps = 20;
static const float kIsotropicPhase = 1.0f / (4.0f * kPi);

[numthreads(8, 8, 1)]
void CSMain(uint3 tid : SV_DispatchThreadID)
{
    if (tid.x >= g_size.x || tid.y >= g_size.y) {
        return;
    }

    const float2 uv = (float2(tid.xy) + 0.5f) / float2(g_size.xy);
    const float muSun = uv.x * 2.0f - 1.0f;
    const float r = max(kBottomRadius + saturate(uv.y) * (kTopRadius - kBottomRadius), kBottomRadius + 0.01f);

    const float3 origin = float3(0.0f, r, 0.0f);
    const float3 sunDir = float3(0.0f, muSun, sqrt(max(0.0f, 1.0f - muSun * muSun)));
    const float groundAlbedo = g_moon.w;

    float3 lSum = float3(0.0f, 0.0f, 0.0f);
    float3 fmsSum = float3(0.0f, 0.0f, 0.0f);

    [loop]
    for (uint i = 0; i < kSqrtSampleCount; ++i) {
        [loop]
        for (uint j = 0; j < kSqrtSampleCount; ++j) {
            const float theta = 2.0f * kPi * (float(i) + 0.5f) / float(kSqrtSampleCount);
            const float phi = acos(1.0f - 2.0f * (float(j) + 0.5f) / float(kSqrtSampleCount));
            const float sinPhi = sin(phi);
            const float3 dir = float3(cos(theta) * sinPhi, cos(phi), sin(theta) * sinPhi);

            float tMax = RaySphereIntersectFar(origin, dir, kTopRadius);
            bool hitGround = false;
            const float tGround = RaySphereIntersectNearest(origin, dir, kBottomRadius);
            if (tGround > 0.0f) {
                tMax = tGround;
                hitGround = true;
            }
            tMax = max(tMax, 0.0f);

            const float dt = tMax / float(kMarchSteps);
            float3 throughput = float3(1.0f, 1.0f, 1.0f);
            float3 luminance = float3(0.0f, 0.0f, 0.0f);
            float3 fms = float3(0.0f, 0.0f, 0.0f);

            [loop]
            for (uint s = 0; s < kMarchSteps; ++s) {
                const float t = (float(s) + 0.5f) * dt;
                const float3 p = origin + dir * t;
                const float pr = max(sqrt(dot(p, p)), kBottomRadius);
                const MediumSample medium = SampleMedium(pr - kBottomRadius, g_sun.w);
                const float3 sigmaS = medium.sigmaSR + float3(medium.sigmaSM, medium.sigmaSM, medium.sigmaSM);
                const float3 stepT = exp(-medium.sigmaT * dt);
                const float3 invSigmaT = 1.0f / max(medium.sigmaT, float3(1e-6f, 1e-6f, 1e-6f));

                const float muL = dot(p / pr, sunDir);
                const float3 sunT = GetTransmittanceToTop(pr, muL) * PlanetShadow(pr, muL);

                const float3 scatter = sunT * sigmaS * kIsotropicPhase;
                luminance += throughput * (scatter - scatter * stepT) * invSigmaT;
                fms += throughput * (sigmaS - sigmaS * stepT) * invSigmaT;
                throughput *= stepT;
            }

            if (hitGround) {
                const float3 hit = origin + dir * tMax;
                const float3 normal = normalize(hit);
                const float muL = dot(normal, sunDir);
                const float3 sunT = GetTransmittanceToTop(kBottomRadius, muL);
                luminance += throughput * sunT * (groundAlbedo / kPi) * saturate(muL);
            }

            lSum += luminance;
            fmsSum += fms;
        }
    }

    const float invCount = 1.0f / float(kSqrtSampleCount * kSqrtSampleCount);
    const float3 l2 = lSum * invCount;
    const float3 fmsMean = fmsSum * invCount;
    const float3 psi = l2 / max(float3(1.0f, 1.0f, 1.0f) - fmsMean, float3(1e-4f, 1e-4f, 1e-4f));

    g_output[tid.xy] = float4(psi, 1.0f);
}
