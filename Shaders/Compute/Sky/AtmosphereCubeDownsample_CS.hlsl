// Downsamples one sky cubemap mip into the next with a 2x2 box filter.
//
// Same filter as SkyCubemapDownsample_CS.hlsl, but driven by the atmosphere constant buffer:
// g_size.xy = destination size, g_size.z = source size. The source SRV is a single-mip view of the
// parent level. Dispatched over all 6 faces (z = face).

#include "Compute/Sky/AtmosphereCommon.hlsli"

RWTexture2DArray<float4> g_output : register(u0);

[numthreads(8, 8, 1)]
void CSMain(uint3 tid : SV_DispatchThreadID)
{
    if (tid.x >= g_size.x || tid.y >= g_size.y) {
        return;
    }

    const uint face = tid.z;
    const uint2 maxSrc = uint2(g_size.z - 1u, g_size.z - 1u);
    const uint2 s0 = min(tid.xy * 2u, maxSrc);
    const uint2 s1 = min(tid.xy * 2u + uint2(1, 1), maxSrc);

    const float4 c00 = g_downsampleSrc.Load(int4(s0.x, s0.y, face, 0));
    const float4 c10 = g_downsampleSrc.Load(int4(s1.x, s0.y, face, 0));
    const float4 c01 = g_downsampleSrc.Load(int4(s0.x, s1.y, face, 0));
    const float4 c11 = g_downsampleSrc.Load(int4(s1.x, s1.y, face, 0));

    g_output[uint3(tid.xy, face)] = (c00 + c10 + c01 + c11) * 0.25f;
}
