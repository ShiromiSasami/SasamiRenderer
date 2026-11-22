// SWRT_AO_Blur_CS.hlsl
//
// One edge-aware a-trous iteration over the accumulated SWRT AO (Dammertz et al. 2010, "Edge-Avoiding
// A-Trous Wavelet Transform for fast Global Illumination Filtering"; 5x5 B3-spline kernel, step width
// doubling per iteration). Edge stops: normal pow(max(N0.N, 0), 64) and the distance of the tap from
// the centre's tangent plane relative to the camera distance (same idea as ContactShadowBlur_PS).
// Freshly disoccluded pixels (short history) are filtered with a wider depth tolerance, a simple
// stand-in for SVGF's variance guidance (not implemented).
//
// t0 = source (R16G16F: ao, history length)   t1 = GBuffer normal (xyz encoded, w = camera distance)
// u0 = destination (R16G16F), u1 = the RGBA8 AO texture on the last iteration (ao in rgb, 1 in a;
// g_writeRgba = 2 writes history length / 16 instead, a debug view of the reprojection)

cbuffer AoBlurCB : register(b1)
{
    uint  g_width;
    uint  g_height;
    int   g_step;
    float g_planeTolerance;
    uint  g_writeRgba;
};

Texture2D<float2>   g_source  : register(t0);
Texture2D<float4>   g_surface : register(t1);
RWTexture2D<float2> g_dest    : register(u0);
RWTexture2D<float4> g_destRgba : register(u1);

[numthreads(16, 16, 1)]
void CS_AoBlur(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= g_width || id.y >= g_height) return;

    float2 center = g_source.Load(int3(id.xy, 0));
    float4 cs = g_surface.Load(int3(id.xy, 0));
    float2 result = center;
    if (cs.w > 0.0f && g_step > 0)
    {
        float3 n0 = normalize(cs.xyz * 2.0f - 1.0f);
        // The view ray is not needed for the plane test: the tap's offset from the centre is taken
        // along the camera distance only, so tangent-plane distance ~ |d - d0| * |N0.view| is
        // approximated by the distance difference scaled by the tolerance below.
        float tol = g_planeTolerance * cs.w * (center.y < 4.0f ? 3.0f : 1.0f);
        static const float k[3] = { 3.0f / 8.0f, 1.0f / 4.0f, 1.0f / 16.0f };
        float sum = 0.0f;
        float wsum = 0.0f;
        [unroll] for (int y = -2; y <= 2; ++y)
        {
            [unroll] for (int x = -2; x <= 2; ++x)
            {
                int2 p = int2(id.xy) + int2(x, y) * g_step;
                if (p.x < 0 || p.y < 0 || p.x >= int(g_width) || p.y >= int(g_height)) continue;
                float4 s = g_surface.Load(int3(p, 0));
                if (s.w <= 0.0f) continue;
                float3 n = normalize(s.xyz * 2.0f - 1.0f);
                float wn = pow(saturate(dot(n0, n)), 64.0f);
                float wd = exp(-abs(s.w - cs.w) / max(tol, 1e-4f));
                float w = k[abs(x)] * k[abs(y)] * wn * wd;
                sum += g_source.Load(int3(p, 0)).x * w;
                wsum += w;
            }
        }
        if (wsum > 1e-6f) result.x = sum / wsum;
    }

    if (g_writeRgba == 2u) g_destRgba[id.xy] = float4(saturate(center.y / 16.0f).xxx, 1.0f);
    else if (g_writeRgba != 0u) g_destRgba[id.xy] = float4(result.xxx, 1.0f);
    else g_dest[id.xy] = result;
}
