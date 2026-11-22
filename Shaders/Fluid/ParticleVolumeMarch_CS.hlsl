// Temporal path, step 1: the ray march of ParticleVolumeMarch.hlsli per pixel into the current-frame images
// (premultiplied RGBA as four halves, and the coverage-weighted hit distance for the resolve's reprojection).

#include "Fluid/ParticleVolumeMarch.hlsli"

cbuffer ParticleVolumeTemporalCB : register(b1)
{
    row_major float4x4 u_prevViewProj;
    float4             u_size;    // w, h, 1/w, 1/h
    float4             u_params;  // x = blend, y = history valid 0/1
};

RWStructuredBuffer<uint2> g_current      : register(u0);
RWStructuredBuffer<float> g_currentDepth : register(u1);

[numthreads(8, 8, 1)]
void CSMain(uint3 dtid : SV_DispatchThreadID)
{
    const uint2 size = uint2(u_size.xy);
    if (dtid.x >= size.x || dtid.y >= size.y) {
        return;
    }
    const float2 pixel = float2(dtid.xy) + 0.5f;  // = SV_POSITION.xy of the pixel shader path
    float depth;
    const float4 color = MarchParticleVolume(pixel * u_size.zw, pixel, depth);
    const uint index = dtid.y * size.x + dtid.x;
    g_current[index] = PackRgba(color);
    g_currentDepth[index] = depth;
}
