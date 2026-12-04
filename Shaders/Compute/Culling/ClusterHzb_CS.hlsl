//
// ClusterHzb_CS.hlsl
// VG-a: reverse-Z min pyramid of the scene depth for the two-pass cluster occlusion
// (ClusterHzb, Shaders/Raster/Geometry/MeshShader/ClusterOcclusion.hlsli). CSCopyDepth writes level
// 0 from the depth texture, CSDownsample one mip step with exactly the footprint of
// HzbDownsample_CS.hlsl (RasterGrid 2010: dst = max(1, src / 2), the last texel of an odd
// dimension also covers the extra row/column). Levels are packed in one float buffer as
// GpuHzbBuilder::ComputeLayout lays them out.
//
// Bindings (ClusterHzb root signature):
//   b0 : HzbLevelConstants (root constants)
//   t0 : g_depth    scene depth (descriptor table)
//   t0, space1 : g_depthArray  directional shadow cascades (descriptor table, CSCopyDepthArray only)
//   u0 : g_pyramid  every level packed, offsets in floats (root UAV)
//

cbuffer HzbLevelConstants : register(b0)
{
    uint g_srcOffset;
    uint g_srcWidth;
    uint g_srcHeight;
    uint g_dstOffset;
    uint g_dstWidth;
    uint g_dstHeight;
    uint g_arraySlice;   // CSCopyDepthArray: cascade slice of g_depthArray
    uint g_reduceShift;  // CSCopyDepthArray: level 0 texel = min over (1 << shift)^2 source texels
    uint g_srcOriginX;   // CSCopyDepthArray: origin of the cascade rect in the slice (shadow atlas)
    uint g_srcOriginY;
};

Texture2D<float> g_depth : register(t0);
Texture2DArray<float> g_depthArray : register(t0, space1);  // directional shadow cascades (own root table)
RWStructuredBuffer<float> g_pyramid : register(u0);

// VG-a shadow cascades: level 0 straight from one slice of the cascade array at a reduced size,
// so a 4096^2 cascade costs a 512^2 pyramid. The min over the whole footprint keeps it
// conservative (a coarser texel is never nearer than any texel it covers); the last texel of a
// size that does not divide evenly also covers the remainder (clamped reads).
[numthreads(8, 8, 1)]
void CSCopyDepthArray(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= g_dstWidth || dtid.y >= g_dstHeight)
    {
        return;
    }
    const uint step = 1u << g_reduceShift;
    const uint x0 = dtid.x * step;
    const uint y0 = dtid.y * step;
    const uint x1 = (dtid.x == g_dstWidth - 1u) ? g_srcWidth : min(x0 + step, g_srcWidth);
    const uint y1 = (dtid.y == g_dstHeight - 1u) ? g_srcHeight : min(y0 + step, g_srcHeight);
    float result = 1.0f;
    for (uint y = y0; y < y1; ++y)
    {
        for (uint x = x0; x < x1; ++x)
        {
            result = min(result, g_depthArray.Load(int4(x + g_srcOriginX, y + g_srcOriginY, g_arraySlice, 0)));
        }
    }
    g_pyramid[g_dstOffset + dtid.y * g_dstWidth + dtid.x] = result;
}

[numthreads(8, 8, 1)]
void CSCopyDepth(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= g_dstWidth || dtid.y >= g_dstHeight)
    {
        return;
    }
    g_pyramid[g_dstOffset + dtid.y * g_dstWidth + dtid.x] = g_depth.Load(int3(dtid.xy, 0));
}

[numthreads(8, 8, 1)]
void CSDownsample(uint3 dtid : SV_DispatchThreadID)
{
    const uint x = dtid.x;
    const uint y = dtid.y;
    if (x >= g_dstWidth || y >= g_dstHeight)
    {
        return;
    }

    const uint xs = 2 * x;
    const uint ys = 2 * y;
    const uint xe = xs + (((g_srcWidth & 1u) != 0u && x == g_dstWidth - 1u) ? 2u : 1u);
    const uint ye = ys + (((g_srcHeight & 1u) != 0u && y == g_dstHeight - 1u) ? 2u : 1u);

    float result = g_pyramid[g_srcOffset + min(ys, g_srcHeight - 1u) * g_srcWidth + min(xs, g_srcWidth - 1u)];
    for (uint sy = ys; sy <= ye; ++sy)
    {
        const uint ry = min(sy, g_srcHeight - 1u);
        for (uint sx = xs; sx <= xe; ++sx)
        {
            const uint rx = min(sx, g_srcWidth - 1u);
            result = min(result, g_pyramid[g_srcOffset + ry * g_srcWidth + rx]);
        }
    }
    g_pyramid[g_dstOffset + y * g_dstWidth + x] = result;
}
