// Aerial perspective volume (AP-1, 32x32x32 froxels), Hillaire 2020 section 5.4 / UE SkyAtmosphere
// "camera aerial perspective volume".
//
// One thread per froxel column: the view ray through the column centre is marched from the camera, and at
// the far edge of every depth slice the in-scattered luminance (sun + moon, single scattering through the
// transmittance LUT + the multiple-scattering LUT, same terms as AtmosphereSkyView_CS) and the mean
// transmittance are written. Slice k ends at maxKm * ((k + 1) / N)^2 (quadratic, so the near slices are
// short; UE distributes linearly over 96 km, the paper over 32 km). The apply pass
// (AerialPerspective_PS.hlsl) uses the same mapping. No shadowing of the medium (the UE default too).
//
// Constants: the sky fields of AtmosphereConstants are used as in the other kernels; the star and filter
// fields, unused here, carry the camera:
//   g_stars    xyz camera forward (unit, world), w tan(fovY / 2)
//   g_starAxis xyz camera right   (unit, world), w aspect ratio (width / height)
//   g_filter   xyz camera up      (unit, world), w maxKm (distance of the last slice, atmosphere km)
//   g_size     x, y columns, z slices

#include "Compute/Sky/AtmosphereCommon.hlsli"

RWTexture3D<float4> g_output : register(u0);

static const uint kSubSteps = 4;   // integration steps per slice

[numthreads(8, 8, 1)]
void CSMain(uint3 tid : SV_DispatchThreadID)
{
    if (tid.x >= g_size.x || tid.y >= g_size.y) {
        return;
    }

    const float2 uv = (float2(tid.xy) + 0.5f) / float2(g_size.xy);
    const float2 ndc = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    const float3 dir = normalize(g_stars.xyz + g_starAxis.xyz * (ndc.x * g_stars.w * g_starAxis.w)
                                 + g_filter.xyz * (ndc.y * g_stars.w));
    // Same viewer as the sky-view LUT, so the haze converges to the sky colour at the horizon.
    const float viewerR = kBottomRadius + g_moonIllum.w;
    const float3 origin = float3(0.0f, viewerR, 0.0f);
    const uint sliceCount = g_size.z;
    const float maxKm = g_filter.w;

    const float3 toLight[2] = { g_sun.xyz, g_moon.xyz };
    const float3 illuminance[2] = { g_sunIllum.rgb, g_moonIllum.rgb };
    float phaseR[2];
    float phaseM[2];
    bool lightActive[2];
    [unroll]
    for (uint k = 0; k < 2; ++k) {
        const float cosTheta = dot(dir, toLight[k]);
        phaseR[k] = RayleighPhase(cosTheta);
        phaseM[k] = MiePhase(cosTheta);
        lightActive[k] = any(illuminance[k] > 0.0f);
    }

    float3 luminance = float3(0.0f, 0.0f, 0.0f);
    float3 throughput = float3(1.0f, 1.0f, 1.0f);
    float previousT = 0.0f;

    [loop]
    for (uint slice = 0; slice < sliceCount; ++slice) {
        const float x = (float(slice) + 1.0f) / float(sliceCount);
        const float sliceEnd = maxKm * x * x;
        const float dt = (sliceEnd - previousT) / float(kSubSteps);

        [loop]
        for (uint s = 0; s < kSubSteps; ++s) {
            const float tm = previousT + (float(s) + 0.5f) * dt;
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

            // Hillaire 2015 energy-conserving step integration, as in the sky-view LUT.
            const float3 stepT = exp(-medium.sigmaT * dt);
            const float3 invSigmaT = 1.0f / max(medium.sigmaT, float3(1e-6f, 1e-6f, 1e-6f));
            luminance += throughput * (scatter - scatter * stepT) * invSigmaT;
            throughput *= stepT;
        }
        previousT = sliceEnd;

        const float meanT = dot(throughput, float3(1.0f, 1.0f, 1.0f) / 3.0f);
        g_output[uint3(tid.xy, slice)] = float4(luminance * g_sunIllum.w, meanT);
    }
}
