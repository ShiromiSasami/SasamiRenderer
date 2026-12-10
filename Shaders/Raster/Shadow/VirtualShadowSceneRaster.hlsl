//
// VirtualShadowSceneRaster.hlsl
// Scene caster pass of the virtual shadow map (stage VSM-V3b, VirtualShadowFrameRenderer): the
// scene's shadow draw callback draws its meshes once per clipmap level with CameraCB.u_mvp =
// model * level viewProjection (ClipmapLevel::viewProjection, reverse-Z orthographic), over the
// level's whole 16384^2 virtual viewport. The pixel shader is the one of VirtualShadowRaster.hlsl:
// look the texel's page up, drop unmapped pages, atomic max of the reverse-Z depth into the pool.
//
// Bindings (inline root descriptors, see VirtualShadowFrameRenderer):
//   b1 : VsmLevelCB   level index and pool width, one 256-byte slot per level
//   u0 : g_pageTable  physical page per (level, page) or 0xFFFFFFFF (written by CSAllocate)
//   b0 : CameraCB     per draw item, bound by the shadow draw callback at root 2
//   u1 : g_pool       (poolPagesPerAxis * 128)^2 depths as uint, cleared by CSClearPool
//

#define PAGE_SIZE 128u
#define PAGES_PER_AXIS 128u
#define PAGES_PER_LEVEL (PAGES_PER_AXIS * PAGES_PER_AXIS)
#define UNMAPPED_PAGE 0xFFFFFFFFu

cbuffer CameraCB : register(b0)
{
    row_major float4x4 u_mvp;
    row_major float4x4 u_world;
};

cbuffer VsmLevelCB : register(b1)
{
    uint g_level;
    uint g_poolPagesPerAxis;
    uint2 g_levelPad;
};

RWStructuredBuffer<uint> g_pageTable : register(u0);
RWStructuredBuffer<uint> g_pool : register(u1);

float4 VSMain(float3 position : POSITION) : SV_Position
{
    return mul(float4(position, 1.0f), u_mvp);
}

void PSMain(float4 svPosition : SV_Position)
{
    const uint2 texel = uint2(svPosition.xy);
    const uint2 page = texel / PAGE_SIZE;
    const uint physical = g_pageTable[g_level * PAGES_PER_LEVEL + page.y * PAGES_PER_AXIS + page.x];
    if (physical == UNMAPPED_PAGE)
    {
        return;
    }
    const uint poolSize = g_poolPagesPerAxis * PAGE_SIZE;
    const uint2 poolTexel = uint2(physical % g_poolPagesPerAxis, physical / g_poolPagesPerAxis) * PAGE_SIZE
                            + texel % PAGE_SIZE;
    // Depth clip is off (casters outside the slab are pancaked onto it), so clamp here.
    InterlockedMax(g_pool[poolTexel.y * poolSize + poolTexel.x], asuint(saturate(svPosition.z)));
}
