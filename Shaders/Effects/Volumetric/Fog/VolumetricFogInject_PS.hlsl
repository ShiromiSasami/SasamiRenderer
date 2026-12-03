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

// Medium of one froxel at p: (S, sigma_t) with S = in-scattered radiance * sigma_s.
float4 FroxelMedium(float3 p, float3 dir)
{
    float sigmaT = FogExtinction(p);
    if (sigmaT <= 1e-7f) return 0.0f;
    return float4(FogInScatter(p, dir) * (sigmaT * g_fogMedium.w), sigmaT);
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
            FogIntegrateStep(camPos + dir * (0.5f * (d0 + d1)), dir, d1 - d0, scatter, transmittance);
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

    float3 scatter = 0.0f;
    float transmittance = 1.0f;
    [loop]
    for (uint k = 0; k < (uint)FROXEL_SLICES; ++k)
    {
        float d0 = FroxelEdgeDistance(float(k));
        float d1 = FroxelEdgeDistance(float(k + 1));
        float dj = FroxelEdgeDistance(float(k) + jitter);
        if (k == 0u) dj = d1 * jitter;   // the first slice starts at the camera, not at FROXEL_NEAR
        float4 medium = FroxelMedium(camPos + dir * dj, dir);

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
