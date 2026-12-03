// ClusterOcclusion.hlsli - sphere vs HZB occlusion test for the virtual-geometry cluster select
// (VG-a, two-pass occlusion: Karis, "Nanite: A Deep Dive", SIGGRAPH 2021; Unity Japan VMesh,
// CEDEC 2024, ClusterOcclusion against a depth pyramid - design only, no code taken).
//
// The pyramid is ClusterHzb's: reverse-Z (near 1, far 0), every level packed in one float buffer
// as GpuHzbBuilder::ComputeLayout lays it out (dim = max(1, prev / 2) until 1x1), each texel the
// MIN (farthest) depth of its footprint, the last texel of an odd dimension also covering the
// extra row/column (RasterGrid 2010). Pixel (0,0) is the top-left of the depth texture.
//
// A sphere is occluded when its nearest depth (the max over the 8 corners of its AABB, projected)
// is strictly farther than the farthest depth under its screen rectangle. Anything that touches
// the near plane or the camera is reported visible.
//
// orthographic (VG-a shadow cascades): the camera/near-plane tests are skipped (w is 1 and there
// is no eye point); a corner in front of the near plane has ndc.z > 1, which no stored depth
// exceeds, so such a sphere stays visible. The shadow PSOs' depth bias is negative (pushes depth
// away from the light, ShadowRasterizerState.h), so a culled caster's biased depth is farther still.

#ifndef CLUSTER_OCCLUSION_HLSLI
#define CLUSTER_OCCLUSION_HLSLI

static const float kOcclusionDepthEpsilon = 1e-6f;

// Size and float offset of HZB level 'level' of a w x h pyramid.
void HzbLevelLayout(uint w, uint h, uint level, out uint levelW, out uint levelH, out uint offset)
{
    levelW = w;
    levelH = h;
    offset = 0u;
    for (uint l = 0u; l < level; ++l)
    {
        offset += levelW * levelH;
        levelW = max(1u, levelW / 2u);
        levelH = max(1u, levelH / 2u);
    }
}

bool IsSphereOccludedByHzb(float3 center, float radius, row_major float4x4 vp, float3 cameraPos, float zNear,
                           bool orthographic, uint hzbW, uint hzbH, uint hzbLevels, StructuredBuffer<float> hzb)
{
    if (hzbLevels == 0u || hzbW == 0u || hzbH == 0u)
        return false;
    if (!orthographic && length(center - cameraPos) < radius + 2.0f * zNear)
        return false;

    float2 uvMin = float2(1.0f, 1.0f);
    float2 uvMax = float2(0.0f, 0.0f);
    float nearestDepth = 0.0f;
    [unroll]
    for (uint i = 0u; i < 8u; ++i)
    {
        float3 corner = center + radius * float3((i & 1u) ? 1.0f : -1.0f,
                                                 (i & 2u) ? 1.0f : -1.0f,
                                                 (i & 4u) ? 1.0f : -1.0f);
        float4 clip = mul(float4(corner, 1.0f), vp);
        if (!orthographic && clip.w <= zNear * 0.5f)
            return false;
        float3 ndc = clip.xyz / clip.w;
        float2 uv = float2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f);
        uvMin = min(uvMin, uv);
        uvMax = max(uvMax, uv);
        nearestDepth = max(nearestDepth, ndc.z);
    }

    uvMin = saturate(uvMin);
    uvMax = saturate(uvMax);
    if (uvMax.x < uvMin.x || uvMax.y < uvMin.y)
        return false;

    uint2 dims = uint2(hzbW, hzbH);
    uint2 p0 = min(uint2(floor(uvMin * float2(dims))), dims - 1u);
    uint2 p1 = min(uint2(floor(uvMax * float2(dims))), dims - 1u);

    // Smallest level at which the rectangle spans at most 2 texels per axis.
    uint extent = max(p1.x - p0.x, p1.y - p0.y);
    uint level = (extent > 1u) ? (firstbithigh(extent - 1u) + 1u) : 0u;
    while (level + 1u < hzbLevels && (((p1.x >> level) - (p0.x >> level)) > 1u || ((p1.y >> level) - (p0.y >> level)) > 1u))
    {
        ++level;
    }
    level = min(level, hzbLevels - 1u);

    uint levelW, levelH, offset;
    HzbLevelLayout(hzbW, hzbH, level, levelW, levelH, offset);
    uint2 t0 = min(p0 >> level, uint2(levelW - 1u, levelH - 1u));
    uint2 t1 = min(p1 >> level, uint2(levelW - 1u, levelH - 1u));

    // The floor-NPOT footprint can leave the last texel covering 3 source texels, so p >> level
    // may point one past it; the clamp above folds it back, and the loop reads every texel in
    // the clamped rectangle (at most 2x2 here, a little more only where the clamp merged).
    float farthest = 1.0f;
    for (uint y = t0.y; y <= t1.y; ++y)
    {
        for (uint x = t0.x; x <= t1.x; ++x)
        {
            farthest = min(farthest, hzb[offset + y * levelW + x]);
        }
    }
    return nearestDepth < farthest - kOcclusionDepthEpsilon;
}

#endif
