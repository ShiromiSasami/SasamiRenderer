#ifndef SASAMI_GI_PROBE_BOUNCE_HLSLI
#define SASAMI_GI_PROBE_BOUNCE_HLSLI

// Multi-bounce term for probe-ray hits (DDGI, Majercik et al. 2019, sec. 4; RTXGI
// DDGIProbeTraceRays "infinite bounce"): a hit surface also reflects the irradiance the probe
// grid already holds at that point, so each bake pass adds one more bounce. Reads the probe
// buffer being written (g_probeSHOutput, u0), with the grid layout from GIUpdateCB.
// GI_Common.hlsli cannot be included here: its GIProbeGridCB (b2) reuses the same names, and
// it reads the t10 SRV, not this UAV. The sampling below mirrors GI_SampleProbeGrid
// (normal bias, trilinear x DDGI Chebyshev visibility x wrap weight, cosine-lobe SH with the
// Sloan 2008 Hanning window) so a bounce sees what the deferred lighting would.
// Probes written by this same dispatch may be read before or after their update; the bake
// therefore varies slightly from run to run.

float3 GIBounce_EvaluateIrradiance(uint probeIdx, float3 n)
{
    uint base = probeIdx * kSHCount;
    float x = n.x, y = n.y, z = n.z;
    const float w1 = 0.75f;
    const float w2 = 0.25f;
    float3 irr =
        g_probeSHOutput[base + 0].rgb * (0.282095f * 3.14159265f) +
        g_probeSHOutput[base + 1].rgb * ((0.488603f * y) * 2.09439510f * w1) +
        g_probeSHOutput[base + 2].rgb * ((0.488603f * z) * 2.09439510f * w1) +
        g_probeSHOutput[base + 3].rgb * ((0.488603f * x) * 2.09439510f * w1) +
        g_probeSHOutput[base + 4].rgb * ((1.092548f * x * y) * 0.78539816f * w2) +
        g_probeSHOutput[base + 5].rgb * ((1.092548f * y * z) * 0.78539816f * w2) +
        g_probeSHOutput[base + 6].rgb * ((0.315392f * (3.0f * z * z - 1.0f)) * 0.78539816f * w2) +
        g_probeSHOutput[base + 7].rgb * ((1.092548f * x * z) * 0.78539816f * w2) +
        g_probeSHOutput[base + 8].rgb * ((0.546274f * (x * x - y * y)) * 0.78539816f * w2);
    return max(irr, 0.0f);
}

// Twin of GI_SampleProbeVisibilityMoments (GI_Common.hlsli) on the u0 buffer.
float2 GIBounce_SampleVisibilityMoments(uint probeCount, uint probeIdx, float3 dir)
{
    uint texels[4];
    float weights[4];
    GI_VisBilinearTaps(dir, texels, weights);
    float2 moments = 0.0f;
    [unroll]
    for (uint i = 0; i < 4; ++i)
    {
        moments += g_probeSHOutput[GI_VisElementIndex(probeCount, probeIdx, texels[i])].xy * weights[i];
    }
    return moments;
}

// Irradiance E at a hit point (worldPos, normal) from the probe grid; 0 outside it.
float3 GIBounce_SampleIrradiance(float3 worldPos, float3 normal)
{
    const float minSpacing = min(min(g_probeSpacing.x, g_probeSpacing.y), g_probeSpacing.z);
    const float3 biasedPos = worldPos + normal * (0.25f * minSpacing);
    const float3 local = (biasedPos - g_probeOrigin) / max(g_probeSpacing, float3(1e-6f, 1e-6f, 1e-6f));
    const int3 maxCoord = int3((int)g_probeCountX - 1, (int)g_probeCountY - 1, (int)g_probeCountZ - 1);
    if (any(local < -1.0f) || any(local > float3(maxCoord) + 1.0f))
        return (float3)0;

    const int3 c0 = clamp((int3)floor(local), int3(0, 0, 0), maxCoord);
    const float3 t = saturate(local - float3(c0));
    const uint probeCount = g_probeTotalCount;

    float3 accumIrr = (float3)0;
    float  accumW   = 0.0f;
    [unroll]
    for (uint i = 0; i < 8; ++i)
    {
        const int3 offset = int3(i & 1u, (i >> 1u) & 1u, (i >> 2u) & 1u);
        const uint3 coord = (uint3)clamp(c0 + offset, int3(0, 0, 0), maxCoord);
        const float3 tw = lerp(1.0f - t, t, float3(offset));
        const float trilinear = tw.x * tw.y * tw.z;
        const uint gridIdx = coord.x + coord.y * g_probeCountX + coord.z * g_probeCountX * g_probeCountY;
        // Same sparse lookup as GI_GridProbeIndex (GI_Common.hlsli); -1 = no probe at this grid point.
        const int storedIdx = (int)g_probeSHOutput[GI_GridToProbeElement(probeCount, gridIdx)][gridIdx & 3u];
        if (storedIdx < 0)
            continue;
        const uint probeIdx = (uint)storedIdx;
        // Relocated position, as GI_ProbeOffset (GI_Common.hlsli) on the u0 buffer.
        const uint shBase = probeIdx * kSHCount;
        const float3 probePos = g_probeOrigin + float3(coord) * g_probeSpacing
                              + float3(g_probeSHOutput[shBase + 1u].w, g_probeSHOutput[shBase + 2u].w,
                                       g_probeSHOutput[shBase + 3u].w);

        const float3 toProbe = probePos - worldPos;
        const float3 dirToProbe = toProbe * rsqrt(max(dot(toProbe, toProbe), 1e-12f));
        const float3 toBiased = biasedPos - probePos;
        const float dist = length(toBiased);
        const float3 dir = dist > 1e-4f ? toBiased / dist : -normal;
        const float vis = GI_VisProbeWeight(normal, dirToProbe,
                                            GIBounce_SampleVisibilityMoments(probeCount, probeIdx, dir), dist)
                        * GI_ProbeClassWeight(g_probeSHOutput[probeIdx * 9u].w, g_probeBackfaceThreshold);

        const float3 irr = GIBounce_EvaluateIrradiance(probeIdx, normal);
        accumIrr += irr * (trilinear * vis);
        accumW   += trilinear * vis;
    }
    return accumIrr / max(accumW, 1e-12f);
}

#endif // SASAMI_GI_PROBE_BOUNCE_HLSLI
