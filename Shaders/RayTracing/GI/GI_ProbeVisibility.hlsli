#ifndef SASAMI_GI_PROBE_VISIBILITY_HLSLI
#define SASAMI_GI_PROBE_VISIBILITY_HLSLI

// =============================================================================
// GI_ProbeVisibility.hlsli
// Per-probe visibility as in DDGI (Majercik et al. 2019, "Dynamic Diffuse Global Illumination with
// Ray-Traced Irradiance Fields", sec. 3; RTXGI DDGIProbeBlendingCS / DDGIGetVolumeIrradiance):
// each probe keeps an octahedral map of the mean ray distance and the mean squared distance, and
// a shading point is weighted by Chebyshev's bound P(d <= dist) from those two moments.
//
// Storage: after the SH block of the probe buffer (probeCount * 9 float4), GI_VIS_TEXELS float4
// per probe, texel (x, y) at probeCount * 9 + probe * GI_VIS_TEXELS + y * GI_VIS_RES + x,
// .x = E[d], .y = E[d^2], .z = accumulated ray weight (bake only), .w unused.
// No buffers are declared here: the includers read from their own binding (t10 SRV for lighting,
// u0 UAV for the bake) with the indices and weights computed below.
//
// Deviations from RTXGI: 8x8 texels with no border (RTXGI 16x16 incl. a 1-texel border), so the
// bilinear lookup wraps across the octahedral edges in GI_VisWrapTexel instead of reading border
// texels; plain structured buffer, so the bilinear filter is done by hand.
// =============================================================================

#define GI_VIS_RES 8u
#define GI_VIS_TEXELS (GI_VIS_RES * GI_VIS_RES)

float2 GI_VisSignNotZero(float2 v)
{
    return float2(v.x >= 0.0f ? 1.0f : -1.0f, v.y >= 0.0f ? 1.0f : -1.0f);
}

// Octahedral mapping (Cigolle et al. 2014), [-1, 1]^2.
float2 GI_VisOctEncode(float3 n)
{
    const float3 a = n / max(abs(n.x) + abs(n.y) + abs(n.z), 1e-12f);
    float2 uv = a.xy;
    if (a.z < 0.0f)
    {
        uv = (1.0f - abs(a.yx)) * GI_VisSignNotZero(a.xy);
    }
    return uv;
}

float3 GI_VisOctDecode(float2 uv)
{
    float3 n = float3(uv, 1.0f - abs(uv.x) - abs(uv.y));
    if (n.z < 0.0f)
    {
        n.xy = (1.0f - abs(n.yx)) * GI_VisSignNotZero(n.xy);
    }
    return normalize(n);
}

float3 GI_VisTexelDirection(uint texel)
{
    const float2 t = float2(texel % GI_VIS_RES, texel / GI_VIS_RES);
    return GI_VisOctDecode((t + 0.5f) * (2.0f / float(GI_VIS_RES)) - 1.0f);
}

// A texel one step past an edge of the octahedral square is the texel on the same edge mirrored
// about the edge's centre ((1, v) and (1, -v) decode to the same direction); a corner maps to the
// opposite corner. Same rule RTXGI uses to fill its border texels.
uint GI_VisWrapTexel(int2 t)
{
    const int last = int(GI_VIS_RES) - 1;
    if (t.x < 0)    { t.x = 0;    t.y = last - t.y; }
    if (t.x > last) { t.x = last; t.y = last - t.y; }
    if (t.y < 0)    { t.y = 0;    t.x = last - t.x; }
    if (t.y > last) { t.y = last; t.x = last - t.x; }
    return uint(t.y) * GI_VIS_RES + uint(t.x);
}

// Bilinear taps (texel index within the probe, weight) for the moments along dir (probe -> point).
void GI_VisBilinearTaps(float3 dir, out uint texels[4], out float weights[4])
{
    const float2 p = (GI_VisOctEncode(dir) * 0.5f + 0.5f) * float(GI_VIS_RES) - 0.5f;
    const float2 base = floor(p);
    const float2 f = p - base;
    const int2 b = int2(base);
    texels[0] = GI_VisWrapTexel(b);
    texels[1] = GI_VisWrapTexel(b + int2(1, 0));
    texels[2] = GI_VisWrapTexel(b + int2(0, 1));
    texels[3] = GI_VisWrapTexel(b + int2(1, 1));
    weights[0] = (1.0f - f.x) * (1.0f - f.y);
    weights[1] = f.x * (1.0f - f.y);
    weights[2] = (1.0f - f.x) * f.y;
    weights[3] = f.x * f.y;
}

uint GI_VisElementIndex(uint probeCount, uint probeIdx, uint texel)
{
    return probeCount * 9u + probeIdx * GI_VIS_TEXELS + texel;
}

// Sparse layout (IrradianceProbeGrid::BuildProbeMapData): only probeCount of the gridCount grid
// points are stored. After the visibility block come two index maps, 4 floats per float4:
// grid index -> stored probe index (-1 = no probe), then stored probe index -> grid index.
// Read entry i as buf[element][i & 3]. A dense grid stores every point (identity maps).
uint GI_GridToProbeElement(uint probeCount, uint gridIdx)
{
    return probeCount * (9u + GI_VIS_TEXELS) + gridIdx / 4u;
}

uint GI_ProbeToGridElement(uint probeCount, uint gridCount, uint probeIdx)
{
    return probeCount * (9u + GI_VIS_TEXELS) + (gridCount + 3u) / 4u + probeIdx / 4u;
}

// Final weight of one probe for a shading point (RTXGI DDGIGetVolumeIrradiance, without the
// trilinear factor): wrap shading toward the probe, Chebyshev visibility floored at 0.05, then
// small weights crushed so a fully occluded probe falls to ~0.003 without a hard cut.
// dirToProbe: shading point -> probe (true position); dist: probe -> biased point.
float GI_VisProbeWeight(float3 normal, float3 dirToProbe, float2 moments, float dist)
{
    const float wrap = max(0.0001f, (dot(dirToProbe, normal) + 1.0f) * 0.5f);
    float weight = wrap * wrap + 0.2f;

    const float mean = moments.x;
    const float variance = abs(mean * mean - moments.y);
    float chebyshev = 1.0f;
    if (dist > mean)
    {
        const float v = dist - mean;
        chebyshev = variance / max(variance + v * v, 1e-12f);
        chebyshev = max(chebyshev * chebyshev * chebyshev, 0.0f);
    }
    weight *= max(0.05f, chebyshev);
    weight = max(0.000001f, weight);

    const float crushThreshold = 0.2f;
    if (weight < crushThreshold)
    {
        weight *= weight * weight * (1.0f / (crushThreshold * crushThreshold));
    }
    return weight;
}

// Sky visibility of a probe (task 20261204-sky-ambient-visibility): the share of its radiance rays
// that miss the scene, projected onto L1 SH (Y00, Y1-1 y, Y10 z, Y11 x; same order as the irradiance
// SH) and stored in SH coefficients 4..7 .w. Lets the sky ambient (GI off) darken under roofs the
// screen-space AO cannot see. Same idea as UE's distance field sky occlusion, read from the probes.
float4 GI_SkyVisibilityBasis(float3 dir)
{
    return float4(0.282095f, 0.488603f * dir.y, 0.488603f * dir.z, 0.488603f * dir.x);
}

// Cosine-weighted visible share of the sky around n, 0..1: the clamped-cosine convolution of the L1 SH
// (A0 = pi, A1 = 2pi/3) divided by pi. Open sky reads 1 for every n, the upper hemisphere only reads
// 1 / 0.5 / 0 for n up / sideways / down.
float GI_EvaluateSkyVisibility(float4 sh, float3 n)
{
    return saturate(0.282095f * sh.x
                    + (2.0f / 3.0f) * 0.488603f * (sh.y * n.y + sh.z * n.z + sh.w * n.x));
}

// Probe classification (RTXGI DDGIProbeClassification: a probe whose back-face share of its fixed
// rays exceeds probeFixedRayBackfaceThreshold, 0.25, sits inside geometry and is turned off).
// The share is stored in SH coefficient 0 .w by GI_ProbeUpdate_CS. An off probe keeps a tiny
// weight instead of 0, so a point whose 8 probes are all off still gets their mean, not black.
// threshold >= 1 disables the classification.
float GI_ProbeClassWeight(float backfaceShare, float threshold)
{
    return (threshold < 1.0f && backfaceShare > threshold) ? 1e-6f : 1.0f;
}

#endif // SASAMI_GI_PROBE_VISIBILITY_HLSLI
