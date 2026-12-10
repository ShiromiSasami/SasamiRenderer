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
    uint   g_frameIndex;          // Jitter seed: bake passes finished so far (same for every dispatch of a pass)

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

    // Probe relocation (GI_RelocateProbe)
    uint   g_relocatePass;        // 1 = this dispatch only moves the probes (SH and visibility untouched)
    uint   g_resetProbeOffset;    // 1 = start from the grid point instead of the stored offset
    float2 g_relocationPad;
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
// Sky visibility: 64 threads x float4 (L1 SH)              = 64*16  = 1024 bytes
// Total 12032 bytes < 32 KB limit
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
// L1 SH of the sky visibility (1 = the radiance ray missed), reduced with gs_shAccum (GI_ProbeSkyVisibility).
groupshared float4 gs_skyAccum[kRaysPerProbe];

// --------------------------------------------------------------------------
// SH projection helpers
// --------------------------------------------------------------------------

// Accumulate radiance projected onto L2 SH basis into an array of float3[9].
#include "GI_ProbeTracing.hlsli"
#include "GI_ProbeVisibility.hlsli"
#include "GI_ProbeBounce.hlsli"

// Probe relocation (RTXGI DDGIProbeRelocationCS; Majercik et al. 2021, "Scaling Probe-Based Real-Time
// Dynamic Global Illumination for Production", JCGT 10(2)): a probe whose back-face share is above 0.25
// sits inside geometry and moves through its closest back face; one closer than kRelocMinFrontface to a
// front face moves toward its farthest front face; any other drifts back toward its grid point. A move is
// kept only while the offset stays inside the ellipsoid of 0.45 x spacing, so the probe stays in its cell.
// The offset is written to SH coefficients 1..3 .w (GI_ProbeOffset in GI_Common.hlsli).
// Deviations from RTXGI: relocation runs in passes of its own before the bake (RTXGI reuses each frame's
// trace), with all 256 visibility directions (RTXGI: the 32 fixed rays), the step toward the farthest
// front face is capped at kRelocMinFrontface instead of 1 world unit, and a probe whose rays escape
// (kRelocMaxMissShare) never moves through a back face: it sees open space, so the back faces belong to a
// single-sided or inward-facing surface (Bistro roofs), and crossing one put the probe into the closed
// attic below (todo114: the near-left roof turned fully black).
static const float kRelocBackfaceThreshold = 0.25f; // RTXGI probeFixedRayBackfaceThreshold
static const float kRelocMinFrontfaceShare = 0.1f;  // kRelocMinFrontface = this x min(spacing)
static const float kRelocMaxMissShare      = 0.1f;

void GI_RelocateProbe(uint threadId, uint shBase, float3 probePos, float3 offset, float2 jitter,
                      float maxDistance, bool hasSceneBvh)
{
    [unroll]
    for (uint vr = 0; vr < kVisRaysPerThread; ++vr)
    {
        const uint rayIdx = threadId + vr * kRaysPerProbe;
        const float3 dir = FibonacciSphereDir(rayIdx, kVisRaysPerProbe, jitter);
        float d = maxDistance * 2.0f; // a miss: a far front face, told apart by d > maxDistance
        if (hasSceneBvh)
        {
            const HitResult hit = TraceClosestHit(probePos, dir, 0.01f, maxDistance);
            if (hit.hit)
            {
                const bool back = dot(GetWorldNormal(hit), dir) > 0.0f && g_twoSidedHits != 1u;
                d = back ? -max(hit.t, 1e-6f) : hit.t;
            }
        }
        gs_visRays[rayIdx] = float4(dir, d);
    }
    GroupMemoryBarrierWithGroupSync();
    if (threadId != 0u)
        return;

    uint backCount = 0u, missCount = 0u;
    float closestBack = 1e27f, closestFront = 1e27f, farthestFront = 0.0f;
    float3 closestBackDir = 0.0f, closestFrontDir = 0.0f, farthestFrontDir = 0.0f;
    [loop]
    for (uint r = 0; r < kVisRaysPerProbe; ++r)
    {
        const float4 ray = gs_visRays[r];
        missCount += ray.w > maxDistance ? 1u : 0u;
        if (ray.w < 0.0f)
        {
            ++backCount;
            if (-ray.w < closestBack) { closestBack = -ray.w; closestBackDir = ray.xyz; }
        }
        else
        {
            if (ray.w < closestFront)  { closestFront = ray.w;  closestFrontDir = ray.xyz; }
            if (ray.w > farthestFront) { farthestFront = ray.w; farthestFrontDir = ray.xyz; }
        }
    }

    const float minFrontface = kRelocMinFrontfaceShare * min(min(g_probeSpacing.x, g_probeSpacing.y), g_probeSpacing.z);
    float3 fullOffset = offset;
    if (backCount > 0u && float(backCount) / float(kVisRaysPerProbe) > kRelocBackfaceThreshold)
    {
        if (float(missCount) / float(kVisRaysPerProbe) <= kRelocMaxMissShare)
        fullOffset = offset + closestBackDir * (closestBack + minFrontface * 0.5f);
    }
    else if (closestFront < minFrontface)
    {
        // Only when the farthest front face is on the other side, so the step never crosses it.
        if (dot(closestFrontDir, farthestFrontDir) <= 0.0f)
            fullOffset = offset + farthestFrontDir * min(farthestFront, minFrontface);
    }
    else
    {
        // Back toward the grid point, never closer than minFrontface to the nearest surface.
        const float len = length(offset);
        const float step = min(closestFront - minFrontface, len);
        if (step > 0.0f)
            fullOffset = offset - offset / len * step;
    }
    const float3 normalized = fullOffset / g_probeSpacing;
    if (dot(normalized, normalized) < 0.45f * 0.45f)
        offset = fullOffset;

    [unroll]
    for (uint c = 1u; c <= 3u; ++c)
    {
        float4 v = g_probeSHOutput[shBase + c];
        v.w = offset[c - 1u];
        g_probeSHOutput[shBase + c] = v;
    }
}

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

    // Rays start at the relocated position (GI_RelocateProbe); a new bake without relocation clears it.
    const uint shBase = globalIdx * kSHCount;
    const float3 offset = g_resetProbeOffset != 0u ? (float3)0
        : float3(g_probeSHOutput[shBase + 1u].w, g_probeSHOutput[shBase + 2u].w, g_probeSHOutput[shBase + 3u].w);
    float3 probePos = g_probeOrigin + float3(coord) * g_probeSpacing + offset;

    // Per-pass + probe-index jitter to decorrelate samples across passes and probes. Keyed on the
    // grid index and the pass (not the dispatch frame) so a probe traces the same rays in the sparse
    // and the dense layout.
    float2 jitter = float2(
        frac(float(g_frameIndex) * 0.61803398875f + float(gridIdx) * 0.31415926f),
        frac(float(g_frameIndex) * 0.38196601125f + float(gridIdx) * 0.27182818f)
    );
    bool hasSceneBvh = (g_tlasNodes[0].leftChild != 0 || g_tlasNodes[0].rightOrCount != 0);
    // DDGI distance: back-face hits are kept short (RTXGI stores -hitT * 0.2 and blends abs()), so
    // they read as occluded; misses and far hits are clamped to 1.5x the cell diagonal (RTXGI
    // probeMaxRayDistance in DDGIProbeBlendingCS), which bounds the variance a far wall adds.
    const float visMaxDistance = length(g_probeSpacing) * 1.5f;

    if (g_relocatePass != 0u)
    {
        GI_RelocateProbe(threadId, shBase, probePos, offset, jitter, visMaxDistance, hasSceneBvh);
        return;
    }

    // ---- Initialise groupshared ----
    [unroll]
    for (uint ci = 0; ci < kSHCount; ++ci)
    {
        gs_shAccum[ci][threadId] = float3(0, 0, 0);
    }
    GroupMemoryBarrierWithGroupSync();

    // ---- Trace ray for this thread ----
    float3 dir = FibonacciSphereDir(threadId, kRaysPerProbe, jitter);

    float3 radiance = (float3)0;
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

    // ---- Visibility rays (distance only, visMaxDistance above) ----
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
    // A miss of the full-length radiance ray is open sky (the visibility rays stop at 1.5 cells).
    gs_skyAccum[threadId] = hit.hit ? (float4)0 : GI_SkyVisibilityBasis(dir) * kWeight;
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
            gs_skyAccum[threadId] += gs_skyAccum[threadId + stride];
        }
        GroupMemoryBarrierWithGroupSync();
    }

    // ---- Thread 0 blends and writes ----
    if (threadId == 0)
    {
        // Back-face share of this pass's visibility rays (the geometry does not change between
        // passes, so it is overwritten, not blended). Read by GI_ProbeClassWeight.
        // A probe whose rays escape (kRelocMaxMissShare, as in GI_RelocateProbe) sees open space, so
        // its back faces belong to a single-sided or inward-facing surface and it stays classified
        // as usable (share 0): culling it left only the dark attic probes under the Bistro roofs.
        uint backCount = 0u, missCount = 0u;
        [loop]
        for (uint r = 0; r < kVisRaysPerProbe; ++r)
        {
            backCount += gs_visRays[r].w < 0.0f ? 1u : 0u;
            missCount += gs_visRays[r].w >= visMaxDistance ? 1u : 0u;
        }
        const bool seesOpenSpace = float(missCount) / float(kVisRaysPerProbe) > kRelocMaxMissShare;
        const float backfaceShare = seesOpenSpace ? 0.0f : float(backCount) / float(kVisRaysPerProbe);

        // Sky visibility blends like the irradiance (full weight on the first pass of a bake).
        const float4 newSky = gs_skyAccum[0];
        [unroll]
        for (uint ci = 0; ci < kSHCount; ++ci)
        {
            float3 newRad   = gs_shAccum[ci][0];
            float4 old      = g_probeSHOutput[shBase + ci];
            float3 blendedRad = lerp(old.rgb, newRad, g_emaAlpha);
            float w = 0.0f;
            if (ci == 0u)
                w = backfaceShare;
            else if (ci <= 3u)
                w = offset[ci - 1u];
            else if (ci <= 7u)
                w = lerp(old.w, newSky[ci - 4u], g_emaAlpha);
            g_probeSHOutput[shBase + ci] = float4(blendedRad, w);
        }
    }
}
