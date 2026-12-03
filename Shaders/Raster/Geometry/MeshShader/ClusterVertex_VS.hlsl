// ClusterVertex_VS.hlsl - mesh-shader-free virtual-geometry draw (render.vgraster cpu|compute).
// One instance per visible cluster, kClusterMaxTriangles * 3 vertices per instance, no index or
// vertex buffer: like the hardware-raster vertex-shader fallback of UE5 Nanite, the vertex shader
// fetches the triangle's corner from the cluster buffers itself. Surplus vertices of a cluster
// with fewer triangles get a NaN position, which makes the rasterizer drop their triangle.
// Reads: t0=ClusterDesc[], t1=VertexBuffer, t2=cluster vertex ids, t6=packed cluster triangles,
//        t10=visible cluster list (absolute cluster indices, written by the CPU or by
//        ClusterVertexCull_CS), b0=CameraCB, b1=DrawCB (clusterOffset = this item's first entry
//        in t10; SV_InstanceID does not include StartInstanceLocation, so the base rides in DrawCB).

#include "Raster/Geometry/MeshShader/MeshShader_Common.hlsli"
#include "Raster/Geometry/MeshShader/MeshShader_ClusterVertex.hlsli"

StructuredBuffer<uint> g_visibleClusters : register(t10);

PSInput VSMain(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
{
    uint clusterIndex = g_visibleClusters[g_draw.clusterOffset + instanceId];
    ClusterDesc c = g_clusters[clusterIndex];

    uint tri    = vertexId / 3u;
    uint corner = vertexId - tri * 3u;
    if (tri >= c.triangleCount)
    {
        PSInput culled = (PSInput)0;
        culled.position = asfloat(0x7FC00000u).xxxx; // NaN: the triangle is discarded
        return culled;
    }

    uint packed = g_clusterTriangles[c.triangleOffset + tri];
    uint local  = (packed >> (corner * 8u)) & 0xFFu;
    PSInput o = MakeVertex(g_clusterVertices[c.vertexOffset + local]);
    o.clusterInfo = uint2(clusterIndex, c.group);
    return o;
}
