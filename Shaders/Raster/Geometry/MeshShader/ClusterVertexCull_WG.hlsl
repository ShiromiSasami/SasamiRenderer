// ClusterVertexCull_WG.hlsl - D3D12 work graph form of ClusterVertexCull_CS.hlsl
// (render.vgraster workgraph, lib_6_8, Work Graphs Tier 1.0). Same per-cluster test
// (ClusterVertexCull_Common.hlsli), but the work is expanded on the GPU instead of one thread
// group per item:
//   ItemNode (entry, one CPU record: grid = ceil(items / 64)) - one thread per item emits a
//     ClusterChunk record sized ceil(clusterCount / 64) groups; items without clusters emit none.
//   ClusterChunk - one thread per cluster; a large mesh is spread over many groups instead of
//     looping inside one group.
// The CPU sets every item's D3D12_DRAW_ARGUMENTS to (vertex count, 0, 0, 0) before the dispatch;
// each ClusterChunk group reserves its survivors with one atomic add on InstanceCount, so the list
// entries of an item stay inside [visibleBase, visibleBase + clusterCount) as in the CS.
// Microsoft D3D12 Work Graphs spec / HelloWorkGraphs sample (broadcasting nodes, SV_DispatchGrid).

#include "Raster/Geometry/MeshShader/ClusterVertexCull_Common.hlsli"

static const uint kWgGroupSize = 64u;
static const uint kWgMaxGrid = 65535u; // NodeMaxDispatchGrid below; must match ClusterVertexRaster.cpp

struct ItemLaunchRecord
{
    uint grid : SV_DispatchGrid; // ceil(g_itemCount / 64)
};

struct ChunkRecord
{
    uint grid : SV_DispatchGrid; // min(ceil(clusterCount / 64), kWgMaxGrid)
    uint itemIndex;
};

[Shader("node")]
[NodeIsProgramEntry]
[NodeLaunch("broadcasting")]
[NodeMaxDispatchGrid(65535, 1, 1)]
[NumThreads(64, 1, 1)]
void ItemNode(DispatchNodeInputRecord<ItemLaunchRecord> input,
              uint itemIndex : SV_DispatchThreadID,
              [MaxRecords(64)] [NodeID("ClusterChunk")] NodeOutput<ChunkRecord> chunkOutput)
{
    uint clusterCount = itemIndex < g_itemCount ? g_items[itemIndex].clusterCount : 0u;
    bool emit = clusterCount != 0u;
    // Called by every thread of the group (thread-group-uniform), with 0 or 1 record each.
    ThreadNodeOutputRecords<ChunkRecord> record = chunkOutput.GetThreadNodeOutputRecords(emit ? 1u : 0u);
    if (emit)
    {
        record.Get().grid = min((clusterCount + kWgGroupSize - 1u) / kWgGroupSize, kWgMaxGrid);
        record.Get().itemIndex = itemIndex;
    }
    record.OutputComplete();
}

groupshared uint gs_visibleCount;
groupshared uint gs_visibleStart;

[Shader("node")]
[NodeLaunch("broadcasting")]
[NodeMaxDispatchGrid(65535, 1, 1)]
[NumThreads(64, 1, 1)]
void ClusterChunk(DispatchNodeInputRecord<ChunkRecord> input,
                  uint3 groupId : SV_GroupID,
                  uint gtid : SV_GroupIndex)
{
    uint itemIndex = input.Get().itemIndex;
    uint gridSize  = input.Get().grid;
    ItemRecord item = g_items[itemIndex];
    float worldScale = ItemWorldScale(item);
    bool  coneCull   = ItemConeCull(item);

    // Only an item with more than kWgMaxGrid * 64 clusters loops; the bound is group-uniform.
    for (uint first = groupId.x * kWgGroupSize; first < item.clusterCount; first += gridSize * kWgGroupSize)
    {
        if (gtid == 0u)
        {
            gs_visibleCount = 0u;
        }
        GroupMemoryBarrierWithGroupSync();

        uint i = first + gtid;
        uint clusterIndex = item.clusterOffset + i;
        bool visible = i < item.clusterCount && IsItemClusterVisible(item, clusterIndex, worldScale, coneCull);
        uint slot = 0u;
        if (visible)
        {
            InterlockedAdd(gs_visibleCount, 1u, slot);
        }
        GroupMemoryBarrierWithGroupSync();

        if (gtid == 0u)
        {
            uint start = 0u;
            if (gs_visibleCount != 0u)
            {
                // InstanceCount of the item's D3D12_DRAW_ARGUMENTS doubles as the list cursor.
                g_args.InterlockedAdd(itemIndex * 16u + 4u, gs_visibleCount, start);
            }
            gs_visibleStart = start;
        }
        GroupMemoryBarrierWithGroupSync();

        if (visible)
        {
            g_visible[item.visibleBase + gs_visibleStart + slot] = clusterIndex;
        }
        GroupMemoryBarrierWithGroupSync(); // gs_* are rewritten by the next iteration
    }
}
