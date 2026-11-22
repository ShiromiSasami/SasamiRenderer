// SWRT_AO_Temporal_CS.hlsl
//
// Temporal accumulation of the raw SWRT ambient occlusion (SWRT_AO_CS writes a fresh, noisy estimate
// every frame). Follows the temporal part of SVGF (Schied et al. 2017, "Spatiotemporal
// Variance-Guided Filtering", sec. 4.1): reproject the pixel's world position into the previous
// frame, read the history with a bilinear footprint whose four taps are each validated by depth and
// normal (taps that fail are dropped and the rest renormalised), and blend with
// alpha = max(1 / (historyLength + 1), 1 / maxHistory). A pixel with no valid tap restarts at length 1.
// Deviations: no colour/variance clamp (the raw 16-spp AO is too noisy for a neighbourhood box to be
// a useful bound), the history length is kept per pixel in .y of the history texture.
//
// t0 = raw AO of this frame (R8G8B8A8, .r)        t1 = previous history (R16G16F: ao, length)
// t2 = GBuffer normal (xyz = N*0.5+0.5, w = linear camera distance) of this frame
// t3 = previous surface metadata (copy of t2 from the previous frame)
// u0 = history write                               u1 = surface metadata write

cbuffer AoTemporalCB : register(b0)
{
    row_major float4x4 g_invVP;
    row_major float4x4 g_prevVP;
    float3 g_cameraPos;
    float  g_maxHistory;
    float3 g_prevCameraPos;
    uint   g_historyValid;
    uint   g_width;
    uint   g_height;
    float  g_depthTolerance;
    float  g_normalThreshold;
};

Texture2D<float4>   g_rawAo          : register(t0);
Texture2D<float2>   g_history        : register(t1);
Texture2D<float4>   g_surface        : register(t2);
Texture2D<float4>   g_historySurface : register(t3);
RWTexture2D<float2> g_outHistory     : register(u0);
RWTexture2D<float4> g_outSurface     : register(u1);

float3 ReconstructWorldPos(uint2 pixel, float cameraDistance)
{
    float ndcX =  ((float(pixel.x) + 0.5f) / float(g_width))  * 2.0f - 1.0f;
    float ndcY = -((float(pixel.y) + 0.5f) / float(g_height)) * 2.0f + 1.0f;
    // Reverse-Z: the far plane is NDC z = 0 (same reconstruction as SWRT_AO_CS).
    float4 farH = mul(float4(ndcX, ndcY, 0.0f, 1.0f), g_invVP);
    float3 rayDir = normalize(farH.xyz / farH.w - g_cameraPos);
    return g_cameraPos + rayDir * cameraDistance;
}

bool TapIsValid(int2 tap, float3 curN, float expectedDistance)
{
    if (tap.x < 0 || tap.y < 0 || tap.x >= int(g_width) || tap.y >= int(g_height)) return false;
    float4 hs = g_historySurface.Load(int3(tap, 0));
    if (hs.w <= 1e-5f) return false;
    float3 histN = normalize(hs.xyz * 2.0f - 1.0f);
    if (dot(curN, histN) < g_normalThreshold) return false;
    return abs(hs.w - expectedDistance) <= expectedDistance * g_depthTolerance;
}

[numthreads(16, 16, 1)]
void CS_AoTemporal(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= g_width || id.y >= g_height) return;

    float  raw = g_rawAo.Load(int3(id.xy, 0)).r;
    float4 surface = g_surface.Load(int3(id.xy, 0));
    g_outSurface[id.xy] = surface;

    if (surface.w <= 0.0f || g_historyValid == 0u)
    {
        g_outHistory[id.xy] = float2(raw, 1.0f);
        return;
    }

    float3 curN = normalize(surface.xyz * 2.0f - 1.0f);
    float3 worldPos = ReconstructWorldPos(id.xy, surface.w);
    float4 prevClip = mul(float4(worldPos, 1.0f), g_prevVP);
    float2 accum = 0.0f;
    float  weightSum = 0.0f;
    if (prevClip.w > 1e-5f)
    {
        float2 prevUv = (prevClip.xy / prevClip.w) * float2(0.5f, -0.5f) + 0.5f;
        float2 prevPos = prevUv * float2(g_width, g_height) - 0.5f;
        int2   base = int2(floor(prevPos));
        float2 f = prevPos - float2(base);
        float  expectedDistance = length(worldPos - g_prevCameraPos);
        [unroll] for (int t = 0; t < 4; ++t)
        {
            int2 o = int2(t & 1, t >> 1);
            int2 tap = base + o;
            float w = (o.x ? f.x : 1.0f - f.x) * (o.y ? f.y : 1.0f - f.y);
            if (w <= 0.0f || !TapIsValid(tap, curN, expectedDistance)) continue;
            accum += g_history.Load(int3(tap, 0)) * w;
            weightSum += w;
        }
    }

    if (weightSum <= 1e-4f)
    {
        g_outHistory[id.xy] = float2(raw, 1.0f);
        return;
    }
    float2 hist = accum / weightSum;
    float histLen = min(hist.y + 1.0f, g_maxHistory);
    g_outHistory[id.xy] = float2(lerp(hist.x, raw, 1.0f / histLen), histLen);
}
