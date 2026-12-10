// VolumetricFogInject_PS.hlsl (VF-1b)
//
// Froxel fog volume: drawn as a full-screen triangle over a FROXEL grid-sized viewport (160x90 by
// default), one pixel per froxel column. Each pixel walks its column's FROXEL_SLICES slices front to
// back, evaluates the medium and its lighting (sun through the CSM, ambient) at each slice centre and
// stores the running (in-scatter, transmittance) at the slice's far edge into a 3D UAV.
// Wronski 2014 ("Volumetric Fog", SIGGRAPH Advances) injects into a 3D texture with one compute thread
// per froxel and integrates with a second 2D dispatch; both are folded into this one pixel pass so the
// shadow map can be read in the PIXEL_SHADER_RESOURCE state the render graph gives it. Integration per
// slice is Hillaire 2015's analytic step.
//
// VF-1c temporal reprojection (Hillaire 2015 / Wronski 2014): with g_fogPrevCamera.w > 0 the
// medium of each froxel (in-scatter S = L * sigma_s, extinction sigma_t) is evaluated at a depth
// jittered inside the slice (frame jitter + an interleaved-gradient offset per column), blended with
// the previous frame's value reprojected through g_fogPrevPV (history weight 1 - w, w = 0.05 by
// default), stored in g_historyOut, and only then integrated. That spreads the 64 slices' sampling
// over time, which removes the slice banding of hard shadow edges and the noise of the medium. A
// froxel whose reprojection leaves the volume takes the new sample only. With w = 0 the pass is the
// VF-1b code path unchanged (slice centres, no history read or write).
// VF-1c-2 clamps the history to the column's neighbouring samples and VF-2c culls the point / spot
// lights per column (both described at their code below).
//
// FG-1b: the water fog sheet is NOT injected here; VolumetricFog_PS marches it per pixel (a 0.4 m
// layer is far thinner than a slice and banded at constant view distance).

#define FOG_SHEET_OUTSIDE_EXTINCTION 1
#include "VolumetricFog_Common.hlsli"

RWTexture3D<float4> g_froxelOut : register(u1);
Texture3D<float4>   g_historyIn : register(t3);
RWTexture3D<float4> g_historyOut : register(u2);
SamplerState        g_froxelSampler : register(s0);

struct PSInput
{
    float4 position : SV_POSITION;
    float2 uv       : TEXCOORD0;
};

// VF-2c per-column light list: before walking its slices, each column intersects its view ray with
// every point / spot light's range sphere and keeps the lights it crosses together with the slice
// interval of the crossing. A slice then evaluates only the lights whose interval holds it, instead of
// every light of the frame (VF-2). Same purpose as the froxel light grid of UE / Frostbite
// (Hillaire 2015), but culled per column in this pass rather than in a separate grid build: the column
// is already one pixel thread, and its exact ray interval is tighter in depth than a grid cell.
// Entry: bits 0-15 light index, 16-21 first slice, 22-27 last slice, 31 spot. More than
// FOG_COLUMN_LIGHT_MAX crossing lights (or g_fogTemporal.w = 0) falls back to every light.
static const uint FOG_COLUMN_LIGHT_MAX = 32;
static uint s_columnLights[FOG_COLUMN_LIGHT_MAX];
static uint s_columnLightCount = 0;
static bool s_columnAllLights = true;

// Slice holding distance d (slice k spans edges k and k + 1; slice 0 starts at the camera).
float FroxelSliceOf(float d)
{
    return clamp(floor(FroxelEdgeIndex(d)), 0.0f, FROXEL_SLICES - 1.0f);
}

void AddColumnLight(uint entry, float4 posRange, float3 camPos, float3 dir)
{
    const float3 oc = posRange.xyz - camPos;
    const float b = dot(oc, dir);
    // Squared distance from the light to the ray through its perpendicular, not dot(oc, oc) - b * b:
    // that difference of two large squares loses a small far light in float.
    const float3 perp = oc - b * dir;
    const float h2 = posRange.w * posRange.w - dot(perp, perp);
    if (h2 <= 0.0f) return;
    const float h = sqrt(h2);
    const float t0 = max(b - h, 0.0f);
    const float t1 = min(b + h, g_fogShape.y);
    if (t1 <= t0) return;
    if (s_columnLightCount >= FOG_COLUMN_LIGHT_MAX)
    {
        s_columnAllLights = true;
        return;
    }
    // One slice of slack each way so a sample on an edge is never culled by rounding.
    const uint first = (uint)max(FroxelSliceOf(t0) - 1.0f, 0.0f);
    const uint last = (uint)min(FroxelSliceOf(t1) + 1.0f, FROXEL_SLICES - 1.0f);
    s_columnLights[s_columnLightCount] = entry | (first << 16) | (last << 22);
    ++s_columnLightCount;
}

void BuildColumnLights(float3 camPos, float3 dir)
{
    s_columnLightCount = 0;
    s_columnAllLights = g_fogTemporal.w < 0.5f;
    const uint pointCount = (uint)u_lightCounts.x;
    const uint spotCount = (uint)u_lightCounts.y;
    // The entry packs slices in 6 bits: more than 64 slices would need a wider entry.
    if (g_fogExtra.y <= 0.0f || s_columnAllLights || max(pointCount, spotCount) > 0xFFFFu || FROXEL_SLICES > 64.0f)
    {
        s_columnAllLights = g_fogExtra.y > 0.0f;
        return;
    }
    for (uint i = 0; i < pointCount && !s_columnAllLights; ++i)
    {
        AddColumnLight(i, g_fogPointLights[i].posRange, camPos, dir);
    }
    for (uint j = 0; j < spotCount && !s_columnAllLights; ++j)
    {
        AddColumnLight(j | 0x80000000u, g_fogSpotLights[j].posRange, camPos, dir);
    }
}

float3 ColumnPunctualInScatter(uint slice, float3 p, float3 dir)
{
    if (s_columnAllLights) return FogPunctualInScatter(p, dir);
    float3 sum = 0.0f;
    for (uint n = 0; n < s_columnLightCount; ++n)
    {
        const uint entry = s_columnLights[n];
        if (slice < ((entry >> 16) & 63u) || slice > ((entry >> 22) & 63u)) continue;
        const uint index = entry & 0xFFFFu;
        sum += (entry & 0x80000000u) ? FogSpotInScatter(index, p, dir) : FogPointInScatter(index, p, dir);
    }
    return sum * g_fogExtra.y;
}

// Medium of one froxel of slice `slice` at p: (S, sigma_t) with S = in-scattered radiance * sigma_s.
float4 FroxelMedium(float3 p, float3 dir, uint slice)
{
    float sigmaT = FogExtinction(p);
    if (sigmaT <= 1e-7f) return 0.0f;
    float3 inScatter = FogSunAmbientInScatter(p, dir);
    if (g_fogExtra.y > 0.0f)
    {
        inScatter += ColumnPunctualInScatter(slice, p, dir);
    }
    return float4(inScatter * (sigmaT * g_fogMedium.w), sigmaT);
}

// Hillaire 2015 analytic step for a given (S, sigma_t).
void IntegrateMedium(float4 medium, float ds, inout float3 scatter, inout float transmittance)
{
    float sigmaT = medium.w;
    if (sigmaT <= 1e-7f) return;
    float stepT = exp(-sigmaT * ds);
    scatter += transmittance * (medium.rgb - medium.rgb * stepT) / sigmaT;
    transmittance *= stepT;
}

float4 PSMain(PSInput input) : SV_TARGET0
{
    uint2 cell = uint2(input.position.xy);
    float2 uv = (float2(cell) + 0.5f) / g_fogView.xy;
    float3 dir = FogViewRay(uv);
    float3 camPos = u_cameraPos.xyz;
    BuildColumnLights(camPos, dir);

    const float newWeight = g_fogPrevCamera.w;
    if (newWeight <= 0.0f)
    {
        float3 scatter = 0.0f;
        float transmittance = 1.0f;
        [loop]
        for (uint k = 0; k < (uint)FROXEL_SLICES; ++k)
        {
            float d0 = FroxelEdgeDistance(float(k));
            float d1 = FroxelEdgeDistance(float(k + 1));
            IntegrateMedium(FroxelMedium(camPos + dir * (0.5f * (d0 + d1)), dir, k), d1 - d0, scatter, transmittance);
            g_froxelOut[uint3(cell, k)] = float4(scatter, transmittance);
        }
        // Colour writes are masked off in the PSO; the target is only bound because the graph bound it.
        return 0.0f;
    }

    // Jitter in slice-index space: frame offset + interleaved gradient noise per column (Jimenez 2014),
    // so neighbouring columns sample different depths in the same frame.
    float ign = frac(52.9829189f * frac(dot(float2(cell), float2(0.06711056f, 0.00583715f))));
    float jitter = frac(g_fogTemporal.x + ign);
    bool historyValid = g_fogTemporal.y > 0.5f;
    bool reject = g_fogTemporal.z > 0.5f;

    // VF-1c-2 history rejection: the history is clamped to the min / max of this frame's samples in
    // slices k-1, k, k+1 of the same column (a 1D neighbourhood clamp, Karis 2014 "High Quality
    // Temporal Supersampling" applied along the froxel column). The sample of slice k+1 is taken one
    // iteration ahead, so the medium is still evaluated once per slice. A light or caster that moved
    // leaves history outside the new samples' range and it is pulled back in this frame instead of
    // fading over ~1 / w frames.
    float4 prevSample = 0.0f;
    float4 sample = FroxelMedium(camPos + dir * (FroxelEdgeDistance(1.0f) * jitter), dir, 0u);   // slice 0 starts at the camera

    float3 scatter = 0.0f;
    float transmittance = 1.0f;
    [loop]
    for (uint k = 0; k < (uint)FROXEL_SLICES; ++k)
    {
        float d0 = FroxelEdgeDistance(float(k));
        float d1 = FroxelEdgeDistance(float(k + 1));
        float4 nextSample = sample;
        if (k + 1u < (uint)FROXEL_SLICES)
        {
            nextSample = FroxelMedium(camPos + dir * FroxelEdgeDistance(float(k + 1) + jitter), dir, k + 1u);
        }
        float4 windowMin = min(sample, nextSample);
        float4 windowMax = max(sample, nextSample);
        if (k > 0u)
        {
            windowMin = min(windowMin, prevSample);
            windowMax = max(windowMax, prevSample);
        }
        float4 medium = sample;
        prevSample = sample;
        sample = nextSample;

        if (historyValid)
        {
            // Reproject the slice centre (not the jittered point): the history stores per-froxel averages.
            float3 centre = camPos + dir * (0.5f * (d0 + d1));
            float4 prevClip = mul(float4(centre, 1.0f), g_fogPrevPV);
            if (prevClip.w > 1e-4f)
            {
                float2 prevNdc = prevClip.xy / prevClip.w;
                float2 prevUv = float2(prevNdc.x * 0.5f + 0.5f, 0.5f - prevNdc.y * 0.5f);
                float prevW = FroxelEdgeIndex(length(centre - g_fogPrevCamera.xyz)) / FROXEL_SLICES;
                if (all(prevUv >= 0.0f) && all(prevUv <= 1.0f) && prevW >= 0.0f && prevW <= 1.0f)
                {
                    float4 history = g_historyIn.SampleLevel(g_froxelSampler, float3(prevUv, prevW), 0.0f);
                    if (reject) history = clamp(history, windowMin, windowMax);
                    medium = lerp(history, medium, newWeight);
                }
            }
        }
        g_historyOut[uint3(cell, k)] = medium;
        IntegrateMedium(medium, d1 - d0, scatter, transmittance);
        g_froxelOut[uint3(cell, k)] = float4(scatter, transmittance);
    }
    return 0.0f;
}
