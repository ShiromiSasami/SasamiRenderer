#ifndef GI_COMMON_HLSLI
#define GI_COMMON_HLSLI

// =============================================================================
// GI_Common.hlsli
// Irradiance Probe Grid — shared HLSL definitions.
//
// Probe data layout: float4[9] per probe  (L2 Spherical Harmonics)
//   .rgb = irradiance SH coefficients
//   .w   = coefficient 0: back-face share (GI_ProbeClassWeight); 1..3: relocation offset xyz
//          (GI_ProbeOffset); 4..7: L1 SH of the sky visibility (GI_ProbeSkyVisibility); 8: 0.
//          Until 2026-11-08 it held an SH fit of the hit distance.
// Then, after all probes' SH: GI_VIS_TEXELS float4 per probe, the octahedral
// distance moments (GI_ProbeVisibility.hlsli).
// Total storage:     (9 + 64) × 16 = 1168 bytes per probe
//
// Grid indexing:  gridIndex = x + y * countX + z * countX * countY. Only grid points
// near geometry are stored (sparse layout); GI_GridProbeIndex maps a grid index to
// the stored probe index the SH / visibility blocks are indexed with.
// =============================================================================

#include "RayTracing/GI/GI_ProbeVisibility.hlsli"

#define GI_SH_COEFFICIENT_COUNT 9

// --------------------------------------------------------------------------
// Probe grid constants (b2, space0)
// Must match GIProbeGridCBData in IrradianceProbeGrid.h exactly.
// --------------------------------------------------------------------------
cbuffer GIProbeGridCB : register(b2)
{
    float3 g_probeOrigin;    // World-space corner (minimum) of the grid
    float  g_giIntensity;    // Global GI multiplier
    float3 g_probeSpacing;   // World-space spacing between adjacent probes
    float  g_giEnabled;      // 1.0 = enabled
    uint   g_probeCountX;
    uint   g_probeCountY;
    uint   g_probeCountZ;
    uint   g_probeTotalCount; // stored probes (<= countX * countY * countZ)
    float  g_probeBackfaceThreshold; // GI_ProbeClassWeight (>= 1 = classification off)
    float  g_probeNormalBias;        // GI_SampleProbeGrid normal offset, x min(spacing)
    float  g_probeDataValid;         // 1.0 = a finished bake is in the buffer, also while GI is off
    float  g_probeGridPad;
}

// Probe L2 SH data (read-only from PBR_PS; read-write from update CS via separate binding)
StructuredBuffer<float4> g_probeSHData : register(t10);

// --------------------------------------------------------------------------
// Helpers
// --------------------------------------------------------------------------

uint GI_ProbeLinearIndex(uint3 coord)
{
    return coord.x + coord.y * g_probeCountX + coord.z * g_probeCountX * g_probeCountY;
}

// Stored probe index of a grid point, or -1 when no probe was placed there.
int GI_GridProbeIndex(uint gridIdx)
{
    return (int)g_probeSHData[GI_GridToProbeElement(g_probeTotalCount, gridIdx)][gridIdx & 3u];
}

// World-space offset of a stored probe from its grid point (probe relocation, GI_ProbeUpdate_CS).
float3 GI_ProbeOffset(uint probeIdx)
{
    const uint base = probeIdx * GI_SH_COEFFICIENT_COUNT;
    return float3(g_probeSHData[base + 1].w, g_probeSHData[base + 2].w, g_probeSHData[base + 3].w);
}

// Hanning window per SH band to suppress ringing (negative lobes) of the L2 fit:
// w_l = 0.5 * (1 + cos(pi * l / (L + 1))), L = 2 -> w0 = 1, w1 = 0.75, w2 = 0.25.
// Peter-Pike Sloan, "Stupid Spherical Harmonics (SH) Tricks", GDC 2008, "Windowing".
// Irradiance only; the distance SH (visibility) is not windowed.
static const float GI_SH_WINDOW_L1 = 0.75;
static const float GI_SH_WINDOW_L2 = 0.25;

// Evaluate probe irradiance for a given world-space normal.
// Uses the same cosine-lobe convolution factors as EvaluateDiffuseIrradianceFromSh in PBR_PS.
float3 GI_EvaluateProbeSH(uint probeIdx, float3 n)
{
    uint base = probeIdx * GI_SH_COEFFICIENT_COUNT;
    float x = n.x, y = n.y, z = n.z;

    const float b0 = 0.282095 * 3.14159265;
    const float b1 = (0.488603 * y) * 2.09439510 * GI_SH_WINDOW_L1;
    const float b2 = (0.488603 * z) * 2.09439510 * GI_SH_WINDOW_L1;
    const float b3 = (0.488603 * x) * 2.09439510 * GI_SH_WINDOW_L1;
    const float b4 = (1.092548 * x * y) * 0.78539816 * GI_SH_WINDOW_L2;
    const float b5 = (1.092548 * y * z) * 0.78539816 * GI_SH_WINDOW_L2;
    const float b6 = (0.315392 * (3.0 * z * z - 1.0)) * 0.78539816 * GI_SH_WINDOW_L2;
    const float b7 = (1.092548 * x * z) * 0.78539816 * GI_SH_WINDOW_L2;
    const float b8 = (0.546274 * (x * x - y * y)) * 0.78539816 * GI_SH_WINDOW_L2;

    float3 irr =
        g_probeSHData[base + 0].rgb * b0 +
        g_probeSHData[base + 1].rgb * b1 +
        g_probeSHData[base + 2].rgb * b2 +
        g_probeSHData[base + 3].rgb * b3 +
        g_probeSHData[base + 4].rgb * b4 +
        g_probeSHData[base + 5].rgb * b5 +
        g_probeSHData[base + 6].rgb * b6 +
        g_probeSHData[base + 7].rgb * b7 +
        g_probeSHData[base + 8].rgb * b8;

    return max(irr, 0.0);
}

// Distance moments (E[d], E[d^2]) of probeIdx along dir (probe -> point), bilinear over the
// probe's octahedral visibility map (GI_ProbeVisibility.hlsli).
float2 GI_SampleProbeVisibilityMoments(uint probeIdx, float3 dir)
{
    uint texels[4];
    float weights[4];
    GI_VisBilinearTaps(dir, texels, weights);
    float2 moments = 0.0;
    [unroll]
    for (uint i = 0; i < 4; ++i)
    {
        moments += g_probeSHData[GI_VisElementIndex(g_probeTotalCount, probeIdx, texels[i])].xy * weights[i];
    }
    return moments;
}

// Weight of probeIdx (at probePos) for the shading point: DDGI wrap shading x Chebyshev
// visibility of the biased point (GI_VisProbeWeight). Replaced the L2-SH distance field with a
// narrow smoothstep (2026-11-08): the SH fit could not follow walls, and its iso-lines showed on
// walls as hard-edged shadow arcs cut at every probe cell.
float GI_ProbeVisibilityWeight(uint probeIdx, float3 probePos, float3 worldPos, float3 biasedPos, float3 normal)
{
    const float3 toProbe = probePos - worldPos;
    const float3 dirToProbe = toProbe * rsqrt(max(dot(toProbe, toProbe), 1e-12));
    const float3 toBiased = biasedPos - probePos;
    const float dist = length(toBiased);
    const float3 dir = dist > 1e-4 ? toBiased / dist : -normal;
    return GI_VisProbeWeight(normal, dirToProbe, GI_SampleProbeVisibilityMoments(probeIdx, dir), dist);
}

// Weights of the 8 probes around worldPos for the given surface normal: trilinear weight combined
// with a per-corner visibility weight so probes on the far side of floors/ceilings/walls don't
// bleed through occluding geometry. probeIdx is -1 (weight 0) where no probe is stored.
void GI_ProbeCornerWeights(float3 worldPos, float3 normal, out int probeIdxOut[8], out float weightOut[8])
{
    // Push the sample point slightly off the surface along its normal so the
    // surface itself isn't misidentified as an occluder (DDGI-style normal bias).
    const float3 biasedPos = worldPos + normal * (g_probeNormalBias * min(min(g_probeSpacing.x, g_probeSpacing.y), g_probeSpacing.z));

    float3 local = (biasedPos - g_probeOrigin) / max(g_probeSpacing, float3(1e-6, 1e-6, 1e-6));

    int3 c0 = clamp((int3)floor(local),
                    int3(0, 0, 0),
                    int3((int)g_probeCountX - 1, (int)g_probeCountY - 1, (int)g_probeCountZ - 1));
    int3 c1 = clamp(c0 + int3(1, 1, 1),
                    int3(0, 0, 0),
                    int3((int)g_probeCountX - 1, (int)g_probeCountY - 1, (int)g_probeCountZ - 1));
    float3 t = saturate(local - float3(c0));

    uint3 coords[8] =
    {
        uint3(c0.x, c0.y, c0.z), uint3(c1.x, c0.y, c0.z),
        uint3(c0.x, c1.y, c0.z), uint3(c1.x, c1.y, c0.z),
        uint3(c0.x, c0.y, c1.z), uint3(c1.x, c0.y, c1.z),
        uint3(c0.x, c1.y, c1.z), uint3(c1.x, c1.y, c1.z),
    };

    float trilinearW[8] =
    {
        (1.0 - t.x) * (1.0 - t.y) * (1.0 - t.z),
        t.x         * (1.0 - t.y) * (1.0 - t.z),
        (1.0 - t.x) * t.y         * (1.0 - t.z),
        t.x         * t.y         * (1.0 - t.z),
        (1.0 - t.x) * (1.0 - t.y) * t.z,
        t.x         * (1.0 - t.y) * t.z,
        (1.0 - t.x) * t.y         * t.z,
        t.x         * t.y         * t.z,
    };

    [unroll]
    for (uint i = 0; i < 8; ++i)
    {
        const int storedIdx = GI_GridProbeIndex(GI_ProbeLinearIndex(coords[i]));
        probeIdxOut[i] = storedIdx;
        weightOut[i] = 0.0;
        if (storedIdx < 0)
            continue;
        const uint probeIdx = (uint)storedIdx;
        // Relocated position for the direction and the visibility test; the trilinear weight stays
        // on the grid point (RTXGI DDGIGetVolumeIrradiance).
        float3 probePos = g_probeOrigin + float3(coords[i]) * g_probeSpacing + GI_ProbeOffset(probeIdx);

        // GI_VisProbeWeight never returns 0, so the sum stays positive while any corner is stored
        // (no trilinear fallback, whose switch-over was itself a visible edge). A cell with no
        // stored corner is away from all RT geometry and gets no probe GI.
        weightOut[i] = trilinearW[i] * GI_ProbeVisibilityWeight(probeIdx, probePos, worldPos, biasedPos, normal)
                     * GI_ProbeClassWeight(g_probeSHData[probeIdx * GI_SH_COEFFICIENT_COUNT].w, g_probeBackfaceThreshold);
    }
}

// Sample the probe grid at worldPos for the given surface normal (GI_ProbeCornerWeights).
// lookupDir is the direction the irradiance is evaluated along (the GTAO bent normal in DeferredLighting_PS);
// the normal bias and the visibility weights keep the surface normal.
float3 GI_SampleProbeGrid(float3 worldPos, float3 normal, float3 lookupDir)
{
    if (g_giEnabled < 0.5 || g_probeTotalCount == 0)
        return (float3)0;

    int probeIdx[8];
    float weights[8];
    GI_ProbeCornerWeights(worldPos, normal, probeIdx, weights);

    float3 accumIrr = (float3)0;
    float  accumW   = 0.0;
    [unroll]
    for (uint i = 0; i < 8; ++i)
    {
        if (probeIdx[i] < 0)
            continue;
        accumIrr += GI_EvaluateProbeSH((uint)probeIdx[i], lookupDir) * weights[i];
        accumW   += weights[i];
    }

    return (accumIrr / max(accumW, 1e-12)) * g_giIntensity;
}

// Visible share of the sky around diffuseDir (.x) and specularDir (.y) at worldPos
// (GI_EvaluateSkyVisibility), blended over the 8 probes with the irradiance weights. Read while GI is
// off, for the sky ambient; 1 (no occlusion) without a finished bake or where no probe is stored.
float2 GI_SampleProbeSkyVisibility(float3 worldPos, float3 normal, float3 diffuseDir, float3 specularDir)
{
    if (g_probeDataValid < 0.5 || g_probeTotalCount == 0)
        return 1.0;

    int probeIdx[8];
    float weights[8];
    GI_ProbeCornerWeights(worldPos, normal, probeIdx, weights);

    float2 accumVis = 0.0;
    float  accumW   = 0.0;
    [unroll]
    for (uint i = 0; i < 8; ++i)
    {
        if (probeIdx[i] < 0)
            continue;
        const uint base = (uint)probeIdx[i] * GI_SH_COEFFICIENT_COUNT;
        const float4 sh = float4(g_probeSHData[base + 4].w, g_probeSHData[base + 5].w,
                                 g_probeSHData[base + 6].w, g_probeSHData[base + 7].w);
        accumVis += float2(GI_EvaluateSkyVisibility(sh, diffuseDir), GI_EvaluateSkyVisibility(sh, specularDir)) * weights[i];
        accumW   += weights[i];
    }

    return accumW > 0.0 ? accumVis / accumW : (float2)1.0;
}

float3 GI_SampleProbeGrid(float3 worldPos, float3 normal)
{
    return GI_SampleProbeGrid(worldPos, normal, normal);
}

#endif // GI_COMMON_HLSLI
