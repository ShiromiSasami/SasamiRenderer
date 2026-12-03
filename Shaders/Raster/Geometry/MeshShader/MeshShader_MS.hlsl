// MeshShader_MS.hlsl - Mesh Shader: per-cluster triangle output for virtual-geometry clusters.
// Reads: t0=ClusterDesc[] (indices from AS payload), t1=VertexBuffer, t2=cluster-local vertex
//        index remap, t6=packed cluster triangles, b0=CameraCB, b1=DrawCB
// Outputs: up to kClusterMaxVertices vertices, up to kClusterMaxTriangles primitives.

#include "Raster/Geometry/MeshShader/MeshShader_Common.hlsli"
#include "Raster/Geometry/MeshShader/MeshShader_ClusterVertex.hlsli"

[numthreads(kClusterMaxTriangles, 1, 1)]
[outputtopology("triangle")]
void MS_Meshlet(
    uint         gtid : SV_GroupThreadID,
    uint         gid  : SV_GroupID,
    in  payload  ASPayload inPayload,
    out vertices PSInput   outVerts[kClusterMaxVertices],
    out indices  uint3     outPrims[kClusterMaxTriangles])
{
    ClusterDesc c = g_clusters[inPayload.clusterIndices[gid]];

    SetMeshOutputCounts(c.vertexCount, c.triangleCount);

    if (gtid < c.vertexCount)
    {
        outVerts[gtid] = MakeVertex(g_clusterVertices[c.vertexOffset + gtid]);
        outVerts[gtid].clusterInfo = uint2(inPayload.clusterIndices[gid], c.group);
    }

    if (gtid < c.triangleCount)
    {
        uint packed = g_clusterTriangles[c.triangleOffset + gtid];
        outPrims[gtid] = uint3(packed & 0xFFu, (packed >> 8) & 0xFFu, (packed >> 16) & 0xFFu);
    }
}
