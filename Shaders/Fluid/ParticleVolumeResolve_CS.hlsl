// Temporal path, step 2: reproject last frame's resolved colour with the hit distance of the current march,
// clamp it to the 3x3 min/max of the current colours (Karis 2014, "High Quality Temporal Supersampling",
// SIGGRAPH Advances) and blend: result = lerp(history, current, blend). The reprojection of a volume uses
// its coverage-weighted mean depth as the surface position, as the cloud accumulation of Schneider 2015.

#include "Fluid/ParticleVolumeMarch.hlsli"

cbuffer ParticleVolumeTemporalCB : register(b1)
{
    row_major float4x4 u_prevViewProj;
    float4             u_size;    // w, h, 1/w, 1/h
    float4             u_params;  // x = blend, y = history valid 0/1
};

RWStructuredBuffer<uint2> g_current      : register(u0);
RWStructuredBuffer<float> g_currentDepth : register(u1);
RWStructuredBuffer<uint2> g_historyRead  : register(u2);
RWStructuredBuffer<uint2> g_historyWrite : register(u3);

float4 FetchHistory(int2 p, int2 size)
{
    const int2 q = clamp(p, int2(0, 0), size - 1);
    return UnpackRgba(g_historyRead[(uint)q.y * (uint)size.x + (uint)q.x]);
}

[numthreads(8, 8, 1)]
void CSMain(uint3 dtid : SV_DispatchThreadID)
{
    const int2 size = int2(u_size.xy);
    if ((int)dtid.x >= size.x || (int)dtid.y >= size.y) {
        return;
    }
    const int2 pixel = int2(dtid.xy);
    const uint index = dtid.y * (uint)size.x + dtid.x;
    const float4 current = UnpackRgba(g_current[index]);

    float4 result = current;
    if (u_params.y > 0.5f) {
        float4 cMin = current;
        float4 cMax = current;
        [unroll]
        for (int dy = -1; dy <= 1; ++dy) {
            [unroll]
            for (int dx = -1; dx <= 1; ++dx) {
                const int2 q = clamp(pixel + int2(dx, dy), int2(0, 0), size - 1);
                const float4 n = UnpackRgba(g_current[(uint)q.y * (uint)size.x + (uint)q.x]);
                cMin = min(cMin, n);
                cMax = max(cMax, n);
            }
        }

        const float2 uv = (float2(pixel) + 0.5f) * u_size.zw;
        const float depth = g_currentDepth[index];
        float2 prevUv = uv;  // nothing hit: reproject at zero motion
        bool reprojected = true;
        if (depth >= 0.0f) {
            const float2 ndcXY = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
            const float4 nearH = mul(float4(ndcXY, 1.0f, 1.0f), u_invViewProj);
            const float4 farH = mul(float4(ndcXY, 0.0f, 1.0f), u_invViewProj);
            reprojected = abs(nearH.w) >= 1e-7f && abs(farH.w) >= 1e-7f;
            if (reprojected) {
                const float3 rayDir = normalize(farH.xyz / farH.w - nearH.xyz / nearH.w);
                const float3 world = u_camPos.xyz + rayDir * depth;
                const float4 prevClip = mul(float4(world, 1.0f), u_prevViewProj);
                reprojected = prevClip.w > 1e-5f;
                prevUv = (prevClip.xy / prevClip.w) * float2(0.5f, -0.5f) + 0.5f;
            }
        }

        if (reprojected && all(prevUv >= 0.0f) && all(prevUv <= 1.0f)) {
            // Bilinear fetch by hand: the history is a structured buffer.
            const float2 pos = prevUv * float2(size) - 0.5f;
            const int2 p0 = int2(floor(pos));
            const float2 f = pos - float2(p0);
            const float4 h = lerp(lerp(FetchHistory(p0, size), FetchHistory(p0 + int2(1, 0), size), f.x),
                                  lerp(FetchHistory(p0 + int2(0, 1), size), FetchHistory(p0 + int2(1, 1), size), f.x),
                                  f.y);
            result = lerp(clamp(h, cMin, cMax), current, u_params.x);
        }
    }
    g_historyWrite[index] = PackRgba(result);
}
