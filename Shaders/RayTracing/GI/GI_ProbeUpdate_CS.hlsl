//
// GI_ProbeUpdate_CS.hlsl
// Incremental irradiance probe update using SWRT BVH ray tracing.
//
// Dispatch:  (probesThisDispatch, 1, 1) thread groups
// Threads:   (64, 1, 1) per group 窶・one group per probe, 64 rays per probe
//
// Each thread traces one ray from the probe centre into the scene,
// projects the returned radiance onto L2 SH (9 coefficients), and
// contributes to a groupshared parallel reduction.
// Thread 0 then blends the new SH with the existing probe data via EMA and writes back.
// Each thread also traces 4 distance-only rays; thread i then folds them into visibility
// texel i of the probe (GI_ProbeVisibility.hlsli).
//

#include "RayTracing/SWRT/SWRT_Common.hlsli"
#include "RayTracing/SWRT/SWRT_LightTypes.hlsli"
#include "Effects/Sky/ProceduralSky/ProceduralSky.hlsli"

// --------------------------------------------------------------------------
// Per-dispatch constants  (b0)
// Must match GIUpdateCBData in IrradianceProbeGrid.h
// --------------------------------------------------------------------------
cbuffer GIUpdateCB : register(b0)
{
    // Probe grid layout
    float3 g_probeOrigin;
    uint   g_probeTotalCount;     // stored probes (sparse layout, GI_ProbeVisibility.hlsli)
    float3 g_probeSpacing;
    uint   g_twoSidedHits;        // 1 = a back-face hit is shaded with the flipped normal instead of rejected; 2 = classify (debug)
    uint   g_probeCountX;
    uint   g_probeCountY;
    uint   g_probeCountZ;
    uint   g_baseProbeIndex;      // First global probe index in this dispatch batch

    // Temporal blending
    float  g_emaAlpha;            // EMA blend weight for new samples (e.g. 0.1)
    float  g_maxTraceDistance;    // Maximum ray distance (scene extent)
    float  g_shadowBias;
    uint   g_frameIndex;          // Monotonic counter for jitter decoration

    // Directional light
    float3 g_dirLightDir;         // Direction *towards* the light (normalised)
    float  g_dirLightIntensity;
    float3 g_dirLightColor;
    float  g_ambientIntensity;

    // Ambient / sky colour
    float3 g_ambientColor;
    uint   g_probesThisDispatch;  // Number of probes updated in this call

    // Punctual lights (point + spot) contributing to probe-ray hit shading.
    uint   g_pointLightCount;
    uint   g_spotLightCount;
    uint   g_punctualLightFalloff; // RendererEnums::PunctualLightFalloff
    float  g_bounceGain;          // Multi-bounce weight (0 = direct + emissive only, 1 = DDGI infinite bounce)

    // Visibility moments (GI_ProbeVisibility.hlsli)
    uint   g_visibilityReset;     // 1 = discard the stored moments (first pass of a new bake)
    float  g_visibilityMinAlpha;  // lower bound of the per-pass blend weight (continuous mode = EMA alpha)
    float  g_probeBackfaceThreshold; // GI_ProbeClassWeight in the bounce lookup (>= 1 = off)
    float  g_skyRadianceScale;    // miss rays only (SA-3c, RenderSettings::giSkyRadianceScale)
}

// --------------------------------------------------------------------------
// Probe SH output buffer
// Layout: float4[9] per probe, indexed as [probeIndex * 9 + coeffIndex].
// --------------------------------------------------------------------------
RWStructuredBuffer<float4> g_probeSHOutput : register(u0);

// --------------------------------------------------------------------------
// Punctual light buffers (t6/t7) — same layout as SWRT reflection/ReSTIR.
// --------------------------------------------------------------------------
StructuredBuffer<GpuPointLightRT> g_pointLights : register(t6);
StructuredBuffer<GpuSpotLightRT>  g_spotLights  : register(t7);

// --------------------------------------------------------------------------
// Groupshared buffers
// Radiance:   9 SH coeffs x 64 threads x float3 = 9*64*12 = 6912 bytes
// Visibility: 256 rays x float4 (dir, clamped distance)  = 256*16 = 4096 bytes
// Total 11008 bytes < 32 KB limit
// --------------------------------------------------------------------------
static const uint kRaysPerProbe = 64u;
static const uint kSHCount      = 9u;
// Distance-only rays per probe for the visibility moments: 4 per thread. DDGI blends 256+ rays per
// probe per frame into its distance map; one pass of this bake must stand on its own (a single
// pass is the whole bake without bounces), so it traces them all at once.
static const uint kVisRaysPerThread = 4u;
static const uint kVisRaysPerProbe  = kRaysPerProbe * kVisRaysPerThread;
// cos^50 lobe per texel, as RTXGI's probeDistanceExponent.
static const float kVisDistanceExponent = 50.0f;

groupshared float3 gs_shAccum[kSHCount][kRaysPerProbe];
groupshared float4 gs_visRays[kVisRaysPerProbe];

// --------------------------------------------------------------------------
// SH projection helpers
// --------------------------------------------------------------------------

// Accumulate radiance projected onto L2 SH basis into an array of float3[9].
#include "GI_ProbeTracing.hlsli"
#include "GI_ProbeVisibility.hlsli"
#include "GI_ProbeBounce.hlsli"

[numthreads(64, 1, 1)]
void CS_ProbeUpdate(
    uint3 groupId  : SV_GroupID,
    uint  threadId : SV_GroupThreadID)
{
    uint localIdx  = groupId.x;
    uint globalIdx = g_baseProbeIndex + localIdx;

    // globalIdx is the stored probe index; its grid point comes from the probe -> grid map.
    uint totalProbes = g_probeTotalCount;
    if (globalIdx >= totalProbes)
        return;

    // Decode 3D grid coordinates
    const uint gridCount = g_probeCountX * g_probeCountY * g_probeCountZ;
    const uint gridIdx = (uint)g_probeSHOutput[GI_ProbeToGridElement(totalProbes, gridCount, globalIdx)][globalIdx & 3u];
    uint tmp = gridIdx;
    uint3 coord;
    coord.x = tmp % g_probeCountX; tmp /= g_probeCountX;
    coord.y = tmp % g_probeCountY; tmp /= g_probeCountY;
    coord.z = tmp;

    float3 probePos = g_probeOrigin + float3(coord) * g_probeSpacing;

    // ---- Initialise groupshared ----
    [unroll]
    for (uint ci = 0; ci < kSHCount; ++ci)
    {
        gs_shAccum[ci][threadId] = float3(0, 0, 0);
    }
    GroupMemoryBarrierWithGroupSync();

    // ---- Trace ray for this thread ----
    // Temporal + probe-index jitter to decorrelate samples across frames and probes. Keyed on the
    // grid index so a probe traces the same rays in the sparse and the dense layout.
    float2 jitter = float2(
        frac(float(g_frameIndex) * 0.61803398875f + float(gridIdx) * 0.31415926f),
        frac(float(g_frameIndex) * 0.38196601125f + float(gridIdx) * 0.27182818f)
    );
    float3 dir = FibonacciSphereDir(threadId, kRaysPerProbe, jitter);

    float3 radiance = (float3)0;
    bool hasSceneBvh = (g_tlasNodes[0].leftChild != 0 || g_tlasNodes[0].rightOrCount != 0);
    HitResult hit = (HitResult)0;
    bool backFaceHit = false;
    if (hasSceneBvh)
    {
        hit = TraceClosestHit(probePos, dir, 0.01f, g_maxTraceDistance);
    }

    if (!hit.hit)
    {
        // Analytical sky (same ProceduralSky.hlsli model SWRT reflection uses for its miss
        // shading) instead of a flat ambient colour, so probes pick up horizon/zenith
        // gradient and sun glow instead of a uniform constant.
        radiance = ComputeSkyColor(dir, normalize(g_dirLightDir), g_dirLightColor, g_dirLightIntensity)
                 * g_ambientIntensity * g_skyRadianceScale;
    }
    else
    {
        GpuInstanceInfo inst = g_instances[hit.instanceIndex];
        GpuMaterial     mat  = g_materials[inst.materialIndex];
        float3 hitPos   = probePos + dir * hit.t;
        float3 hitNorm  = GetWorldNormal(hit);
        // DDGI (Majercik 2019; RTXGI DDGIProbeTraceRays): a back-face hit means the probe
        // sits inside geometry, so it contributes no lit radiance.
        backFaceHit = dot(hitNorm, dir) > 0.0f;
        // Single-sided cards (curtains, foliage, open shells) are drawn two-sided by the
        // rasterizer; optionally treat them the same way here (A/B against DDGI's rejection).
        if (backFaceHit && g_twoSidedHits == 1u)
        {
            hitNorm = -hitNorm;
            backFaceHit = false;
        }
        if (!backFaceHit)
        {
            radiance = ShadePBRAtHit(hitPos, hitNorm, -dir, mat);
            // Multi-bounce (DDGI sec. 4): Lambertian reflection of the irradiance the grid
            // already holds at the hit, E * albedo / pi. One extra bounce per bake pass.
            if (g_bounceGain > 0.0f)
            {
                radiance += SWRT_MaterialDiffuseReflectance(mat) / 3.14159265f
                          * GIBounce_SampleIrradiance(hitPos, hitNorm) * g_bounceGain;
            }
        }
    }

    // Debug classification: the probe stores the share of its rays that missed (b), hit a front
    // face (g) or a back face (r) instead of radiance; SH0 * 0.282095 * 4pi / (4pi) = the share.
    if (g_twoSidedHits == 2u)
        radiance = !hit.hit ? float3(0, 0, 1) : (backFaceHit ? float3(1, 0, 0) : float3(0, 1, 0));

    // ---- Visibility rays (distance only) ----
    // DDGI distance: back-face hits are kept short (RTXGI stores -hitT * 0.2 and blends abs()), so
    // they read as occluded; misses and far hits are clamped to 1.5x the cell diagonal (RTXGI
    // probeMaxRayDistance in DDGIProbeBlendingCS), which bounds the variance a far wall adds.
    const float visMaxDistance = length(g_probeSpacing) * 1.5f;
    [unroll]
    for (uint vr = 0; vr < kVisRaysPerThread; ++vr)
    {
        const uint rayIdx = threadId + vr * kRaysPerProbe;
        const float3 visDir = FibonacciSphereDir(rayIdx, kVisRaysPerProbe, jitter);
        float visDist = visMaxDistance;
        if (hasSceneBvh)
        {
            const HitResult visHit = TraceClosestHit(probePos, visDir, 0.01f, visMaxDistance);
            if (visHit.hit)
            {
                const bool visBack = dot(GetWorldNormal(visHit), visDir) > 0.0f && g_twoSidedHits != 1u;
                visDist = min(visBack ? visHit.t * 0.2f : visHit.t, visMaxDistance);
                // Negative = back face (RTXGI stores -hitT * 0.2); counted for the classification.
                if (visBack)
                    visDist = -max(visDist, 1e-6f);
            }
        }
        gs_visRays[rayIdx] = float4(visDir, visDist);
    }

    // Project onto SH (weight = 4*pi / N for uniform sphere sampling)
    const float kWeight = 4.0f * 3.14159265f / float(kRaysPerProbe);
    float3 contrib[kSHCount];
    [unroll] for (uint c = 0; c < kSHCount; ++c) { contrib[c] = float3(0, 0, 0); }
    ProjectOntoSH(dir, radiance * kWeight, contrib);

    // Write per-thread contribution into groupshared
    [unroll]
    for (uint ci = 0; ci < kSHCount; ++ci)
    {
        gs_shAccum[ci][threadId] = contrib[ci];
    }
    GroupMemoryBarrierWithGroupSync();

    // ---- Visibility moments: thread i owns texel i (GI_VIS_TEXELS == kRaysPerProbe) ----
    // RTXGI DDGIProbeBlendingCS (distance): weight = max(0, dot(texelDir, rayDir))^exponent, moments
    // of d and d^2. The pass result is folded into the stored moments by accumulated ray weight, so
    // the bounce passes of one bake keep adding rays; continuous mode floors the blend at the EMA alpha.
    {
        const float3 texelDir = GI_VisTexelDirection(threadId);
        float sumW = 0.0f;
        float2 sumMoments = 0.0f;
        [loop]
        for (uint r = 0; r < kVisRaysPerProbe; ++r)
        {
            const float4 ray = gs_visRays[r];
            const float c = dot(texelDir, ray.xyz);
            if (c > 0.0f)
            {
                const float w = pow(c, kVisDistanceExponent);
                const float d = abs(ray.w);
                sumW += w;
                sumMoments += w * float2(d, d * d);
            }
        }

        const uint visIndex = GI_VisElementIndex(totalProbes, globalIdx, threadId);
        float4 stored = g_probeSHOutput[visIndex];
        if (g_visibilityReset != 0u)
        {
            stored = float4(visMaxDistance, visMaxDistance * visMaxDistance, 0.0f, 0.0f);
        }
        if (sumW > 1e-6f)
        {
            const float2 passMoments = sumMoments / sumW;
            const float alpha = max(sumW / (stored.z + sumW), g_visibilityMinAlpha);
            stored.xy = lerp(stored.xy, passMoments, alpha);
            stored.z += sumW;
        }
        g_probeSHOutput[visIndex] = stored;
    }

    // ---- Parallel reduction tree (log2(64) = 6 passes) ----
    [unroll]
    for (uint stride = 32u; stride >= 1u; stride >>= 1u)
    {
        if (threadId < stride)
        {
            [unroll]
            for (uint ci = 0; ci < kSHCount; ++ci)
            {
                gs_shAccum[ci][threadId] += gs_shAccum[ci][threadId + stride];
            }
        }
        GroupMemoryBarrierWithGroupSync();
    }

    // ---- Thread 0 blends and writes ----
    if (threadId == 0)
    {
        // Back-face share of this pass's visibility rays (the geometry does not change between
        // passes, so it is overwritten, not blended). Read by GI_ProbeClassWeight.
        uint backCount = 0u;
        [loop]
        for (uint r = 0; r < kVisRaysPerProbe; ++r)
        {
            backCount += gs_visRays[r].w < 0.0f ? 1u : 0u;
        }
        const float backfaceShare = float(backCount) / float(kVisRaysPerProbe);

        uint base = globalIdx * kSHCount;
        [unroll]
        for (uint ci = 0; ci < kSHCount; ++ci)
        {
            float3 newRad   = gs_shAccum[ci][0];
            float3 oldRad   = g_probeSHOutput[base + ci].rgb;
            float3 blendedRad = lerp(oldRad, newRad, g_emaAlpha);
            g_probeSHOutput[base + ci] = float4(blendedRad, ci == 0u ? backfaceShare : 0.0f);
        }
    }
}
