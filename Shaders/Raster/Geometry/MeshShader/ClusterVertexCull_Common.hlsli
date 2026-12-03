// ClusterVertexCull_Common.hlsli - bindings and per-cluster test shared by the compute
// (ClusterVertexCull_CS.hlsl, render.vgraster compute) and work graph
// (ClusterVertexCull_WG.hlsl, render.vgraster workgraph) cluster selections. Both use the same
// root signature (ClusterVertexRaster.cpp m_cullRootSignature), so the selected set is identical.

#ifndef CLUSTER_VERTEX_CULL_COMMON_HLSLI
#define CLUSTER_VERTEX_CULL_COMMON_HLSLI

#define SASAMI_MESH_SHADER_COMMON_SKIP_AS_RESOURCES
#include "Raster/Geometry/MeshShader/MeshShader_Common.hlsli"

// Must match ClusterVertexRaster.cpp ItemRecord (80 bytes)
struct ItemRecord
{
    row_major float4x4 model;
    uint clusterOffset;  // first cluster of the mesh in g_clusters
    uint clusterCount;
    uint visibleBase;    // first entry of this item in g_visible
    uint coneCull;       // 1 = drop back-facing clusters
};

// Must match ClusterVertexRaster.cpp CullCBData
cbuffer CullCB : register(b0)
{
    row_major float4x4 g_viewProj;
    float3 g_cameraPos;
    float  g_lodThresholdPx;
    float  g_projScale;
    float  g_zNear;
    uint   g_itemCount;
    uint   g_groupsX;
}

StructuredBuffer<ClusterDesc> g_clusters : register(t0);
StructuredBuffer<GroupDesc>   g_groups   : register(t1);
StructuredBuffer<ItemRecord>  g_items    : register(t2);
RWStructuredBuffer<uint>      g_visible  : register(u0);
RWByteAddressBuffer           g_args     : register(u1); // D3D12_DRAW_ARGUMENTS per item, 16 bytes

float GroupScreenErrorPx(GroupDesc g, row_major float4x4 model, float worldScale)
{
    float3 wc = mul(float4(g.center, 1.0f), model).xyz;
    return ScreenErrorPx(wc, g.radius * worldScale, g.error * worldScale, g_cameraPos, g_zNear, g_projScale, 0.0f);
}

float ItemWorldScale(ItemRecord item)
{
    return max(length(item.model[0].xyz), max(length(item.model[1].xyz), length(item.model[2].xyz)));
}

bool ItemConeCull(ItemRecord item)
{
    return item.coneCull != 0u && IsUniformScale(item.model);
}

// LOD cut of the cluster DAG, frustum sphere and normal cone (MeshShader_AS.hlsl).
bool IsItemClusterVisible(ItemRecord item, uint clusterIndex, float worldScale, bool coneCull)
{
    ClusterDesc c = g_clusters[clusterIndex];

    float3 worldCenter = mul(float4(c.boundsCenter, 1.0f), item.model).xyz;
    float  worldRadius = c.boundsRadius * worldScale;

    bool lodSelected =
        GroupScreenErrorPx(g_groups[c.group], item.model, worldScale) > g_lodThresholdPx &&
        (c.refinedGroup == kInvalidIndex ||
         GroupScreenErrorPx(g_groups[c.refinedGroup], item.model, worldScale) <= g_lodThresholdPx);
    return lodSelected && IsSphereVisible(worldCenter, worldRadius, g_viewProj) &&
           !(coneCull && IsClusterBackfacing(c.coneAxisCutoffS8, worldCenter, worldRadius, item.model, g_cameraPos));
}

#endif // CLUSTER_VERTEX_CULL_COMMON_HLSLI
