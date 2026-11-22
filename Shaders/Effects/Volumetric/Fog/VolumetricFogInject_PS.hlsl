// VolumetricFogInject_PS.hlsl (VF-1b)
//
// Froxel fog volume: drawn as a full-screen triangle over a FROXEL grid-sized viewport (160x90 by
// default), one pixel per froxel column. Each pixel walks its column's FROXEL_SLICES slices front to
// back, evaluates the medium and its lighting (sun through the CSM, ambient) at each slice centre and
// stores the running (in-scatter, transmittance) at the slice's far edge into a 3D UAV.
// Wronski 2014 ("Volumetric Fog", SIGGRAPH Advances) injects into a 3D texture with one compute thread
// per froxel and integrates with a second 2D dispatch; both are folded into this one pixel pass so the
// shadow map can be read in the PIXEL_SHADER_RESOURCE state the render graph gives it. Integration per
// slice is Hillaire 2015's analytic step. No temporal reprojection or slice jitter yet.

#include "VolumetricFog_Common.hlsli"

RWTexture3D<float4> g_froxelOut : register(u1);

struct PSInput
{
    float4 position : SV_POSITION;
    float2 uv       : TEXCOORD0;
};

float4 PSMain(PSInput input) : SV_TARGET0
{
    uint2 cell = uint2(input.position.xy);
    float2 uv = (float2(cell) + 0.5f) / g_fogView.xy;
    float3 dir = FogViewRay(uv);
    float3 camPos = u_cameraPos.xyz;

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
