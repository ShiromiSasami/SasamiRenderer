//
// VirtualShadowRaster.hlsl
// Virtual shadow map caster pass (UE5 Virtual Shadow Maps, Lauritzen, SIGGRAPH 2021 "Shadows in
// UE5"): each clipmap level is rasterised over its whole 16384^2 virtual viewport (one instance per
// level); the pixel shader looks the texel's page up in the page table, drops texels of unmapped
// pages and keeps the nearest depth in the physical pool with an atomic max (reverse-Z: larger is
// nearer the light, and non-negative floats order like their bits). No depth buffer and no render
// target: the pool is the only output. Stage VSM-V3, checked against a CPU rasteriser by
// `render.vsm raster` (GpuVirtualShadowRasterizer).
//
// Bindings (inline root descriptors, see GpuVirtualShadowRasterizer):
//   t0 : g_params     one VsmRasterParams element
//   t1 : g_levels     per clipmap level: centre xyz, 0.5 / radius
//   t2 : g_vertices   world-space triangle list (xyz, w unused)
//   t3 : g_pageTable  physical page per (level, page) or 0xFFFFFFFF
//   u0 : g_pool       (poolPagesPerAxis * 128)^2 depths as uint, cleared to 0 (far) by the caller
//

#define PAGE_SIZE 128u
#define PAGES_PER_AXIS 128u
#define PAGES_PER_LEVEL (PAGES_PER_AXIS * PAGES_PER_AXIS)
#define UNMAPPED_PAGE 0xFFFFFFFFu

struct VsmRasterParams
{
    float4 right;                     // xyz light right
    float4 up;                        // xyz light up
    float4 forwardHalfInvDepthRange;  // xyz light forward, w = 0.5 / depthRange
    uint poolPagesPerAxis;
    uint pad0;
    uint pad1;
    uint pad2;
};

StructuredBuffer<VsmRasterParams> g_params : register(t0);
StructuredBuffer<float4> g_levels : register(t1);
StructuredBuffer<float4> g_vertices : register(t2);
StructuredBuffer<uint> g_pageTable : register(t3);
RWStructuredBuffer<uint> g_pool : register(u0);

struct VsOut
{
    float4 position : SV_Position;
    nointerpolation uint level : LEVEL;
};

// Same mapping as VirtualShadowClipmap::Project, as clip space: x = 2u - 1, y = 1 - 2v.
VsOut VSMain(uint vertexId : SV_VertexID, uint level : SV_InstanceID)
{
    const VsmRasterParams p = g_params[0];
    const float4 levelData = g_levels[level];
    const float3 rel = g_vertices[vertexId].xyz - levelData.xyz;
    const float u = dot(rel, p.right.xyz) * levelData.w + 0.5f;
    const float v = 0.5f - dot(rel, p.up.xyz) * levelData.w;
    const float depth = 0.5f - dot(rel, p.forwardHalfInvDepthRange.xyz) * p.forwardHalfInvDepthRange.w;

    VsOut o;
    o.position = float4(u * 2.0f - 1.0f, 1.0f - v * 2.0f, depth, 1.0f);
    o.level = level;
    return o;
}

void PSMain(VsOut i)
{
    const VsmRasterParams p = g_params[0];
    const uint2 texel = uint2(i.position.xy);
    const uint2 page = texel / PAGE_SIZE;
    const uint physical = g_pageTable[i.level * PAGES_PER_LEVEL + page.y * PAGES_PER_AXIS + page.x];
    if (physical == UNMAPPED_PAGE)
    {
        return;
    }
    const uint poolSize = p.poolPagesPerAxis * PAGE_SIZE;
    const uint2 poolTexel = uint2(physical % p.poolPagesPerAxis, physical / p.poolPagesPerAxis) * PAGE_SIZE
                            + texel % PAGE_SIZE;
    // Depth clip is off (casters outside the slab are pancaked onto it), so clamp here.
    InterlockedMax(g_pool[poolTexel.y * poolSize + poolTexel.x], asuint(saturate(i.position.z)));
}
