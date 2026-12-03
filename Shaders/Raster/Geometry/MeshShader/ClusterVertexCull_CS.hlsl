// ClusterVertexCull_CS.hlsl - compute cluster selection for the mesh-shader-free draw
// (render.vgraster compute). Same per-cluster tests as MeshShader_AS.hlsl (LOD cut of the
// cluster DAG, frustum sphere, normal cone), but the survivors go to a visible list and a
// D3D12_DRAW_ARGUMENTS record per item that ClusterVertex_VS draws through ExecuteIndirect.
// One thread group per draw item; the dispatch is 2D (groupsX wide) to stay under 65535 groups.
// Each item owns [visibleBase, visibleBase + clusterCount) of the list (a prefix sum computed
// on the CPU), so the list cannot overflow. ClusterVertexCull_WG.hlsl is the work graph form.

#include "Raster/Geometry/MeshShader/ClusterVertexCull_Common.hlsli"

static const uint kCullGroupSize = 64u;

groupshared uint gs_visibleCount;

[numthreads(kCullGroupSize, 1, 1)]
void CSMain(uint3 groupId : SV_GroupID, uint gtid : SV_GroupIndex)
{
    uint itemIndex = groupId.y * g_groupsX + groupId.x;
    if (itemIndex >= g_itemCount)
    {
        return; // uniform across the group, so no thread is left at the barriers below
    }
    ItemRecord item = g_items[itemIndex];

    if (gtid == 0u)
    {
        gs_visibleCount = 0u;
    }
    GroupMemoryBarrierWithGroupSync();

    float worldScale = ItemWorldScale(item);
    bool  coneCull   = ItemConeCull(item);

    for (uint i = gtid; i < item.clusterCount; i += kCullGroupSize)
    {
        uint clusterIndex = item.clusterOffset + i;
        if (IsItemClusterVisible(item, clusterIndex, worldScale, coneCull))
        {
            uint slot;
            InterlockedAdd(gs_visibleCount, 1u, slot);
            g_visible[item.visibleBase + slot] = clusterIndex;
        }
    }

    GroupMemoryBarrierWithGroupSync();
    if (gtid == 0u)
    {
        // VertexCountPerInstance, InstanceCount, StartVertexLocation, StartInstanceLocation
        g_args.Store4(itemIndex * 16u, uint4(kClusterMaxTriangles * 3u, gs_visibleCount, 0u, 0u));
    }
}
