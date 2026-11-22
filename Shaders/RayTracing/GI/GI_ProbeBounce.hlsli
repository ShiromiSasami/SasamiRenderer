#ifndef SASAMI_GI_PROBE_BOUNCE_HLSLI
#define SASAMI_GI_PROBE_BOUNCE_HLSLI

// Multi-bounce term for probe-ray hits (DDGI, Majercik et al. 2019, sec. 4; RTXGI
// DDGIProbeTraceRays "infinite bounce"): a hit surface also reflects the irradiance the probe
// grid already holds at that point, so each bake pass adds one more bounce. Reads the probe
// buffer being written (g_probeSHOutput, u0), with the grid layout from GIUpdateCB.
// GI_Common.hlsli cannot be included here: its GIProbeGridCB (b2) reuses the same names, and
// it reads the t10 SRV, not this UAV. The sampling below mirrors GI_SampleProbeGrid
// (normal bias, trilinear x distance-SH visibility x normal weight, cosine-lobe SH with the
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

float GIBounce_EvaluateDistance(uint probeIdx, float3 d)
{
    uint base = probeIdx * kSHCount;
    float x = d.x, y = d.y, z = d.z;
    float dist =
        g_probeSHOutput[base + 0].w * 0.282095f +
        g_probeSHOutput[base + 1].w * (0.488603f * y) +
        g_probeSHOutput[base + 2].w * (0.488603f * z) +
        g_probeSHOutput[base + 3].w * (0.488603f * x) +
        g_probeSHOutput[base + 4].w * (1.092548f * x * y) +
        g_probeSHOutput[base + 5].w * (1.092548f * y * z) +
        g_probeSHOutput[base + 6].w * (0.315392f * (3.0f * z * z - 1.0f)) +
        g_probeSHOutput[base + 7].w * (1.092548f * x * z) +
        g_probeSHOutput[base + 8].w * (0.546274f * (x * x - y * y));
    return max(dist, 0.05f);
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
    const float band = max(minSpacing * 0.25f, 1e-3f);

    float3 accumIrr = (float3)0;
    float  accumW   = 0.0f;
    float3 fallbackIrr = (float3)0;
    [unroll]
    for (uint i = 0; i < 8; ++i)
    {
        const int3 offset = int3(i & 1u, (i >> 1u) & 1u, (i >> 2u) & 1u);
        const uint3 coord = (uint3)clamp(c0 + offset, int3(0, 0, 0), maxCoord);
        const float3 tw = lerp(1.0f - t, t, float3(offset));
        const float trilinear = tw.x * tw.y * tw.z;
        const uint probeIdx = coord.x + coord.y * g_probeCountX + coord.z * g_probeCountX * g_probeCountY;
        const float3 probePos = g_probeOrigin + float3(coord) * g_probeSpacing;

        float vis = 1.0f;
        const float3 toPoint = biasedPos - probePos;
        const float dist = length(toPoint);
        if (dist >= 1e-4f)
        {
            const float3 dir = toPoint / dist;
            const float estDist = GIBounce_EvaluateDistance(probeIdx, dir);
            vis = smoothstep(estDist + band, estDist - band, dist) * saturate(dot(normal, -dir) + 0.5f);
        }

        const float3 irr = GIBounce_EvaluateIrradiance(probeIdx, normal);
        accumIrr    += irr * (trilinear * vis);
        accumW      += trilinear * vis;
        fallbackIrr += irr * trilinear;
    }
    return accumW < 1e-4f ? fallbackIrr : accumIrr / accumW;
}

#endif // SASAMI_GI_PROBE_BOUNCE_HLSLI
