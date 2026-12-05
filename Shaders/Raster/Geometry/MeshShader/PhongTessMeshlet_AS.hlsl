// PhongTessMeshlet_AS.hlsl - Amplification shader of the mesh-shader Phong tessellation
// (render.tessellation 2). One thread per input triangle: the same off-screen test and per-edge
// distance factors as Tessellation_HS.hlsl's PatchConstants, and one MS group per surviving triangle.
// Reads: b0=CameraCB, b1=DrawCB, t1=vertices, t2=indices (PhongTessMeshlet_Common.hlsli).

#include "Raster/Geometry/MeshShader/MeshShader_Common.hlsli"
#include "Raster/Geometry/MeshShader/MeshShader_ClusterVertex.hlsli"
#include "Raster/Geometry/MeshShader/PhongTessMeshlet_Common.hlsli"
#include "Shared/Common/PhongTessellation.hlsli"

groupshared uint             gs_count;
groupshared PhongTessPayload gs_payload;

float4 ObjectToClip(float3 p)
{
    return mul(mul(float4(p, 1.0f), g_draw.model), g_viewProj);
}

[numthreads(kAsGroupSize, 1, 1)]
void AS_PhongTessMeshlet(uint dtid : SV_DispatchThreadID, uint gtid : SV_GroupThreadID)
{
    if (gtid == 0u)
    {
        gs_count = 0u;
    }
    GroupMemoryBarrierWithGroupSync();

    if (dtid < g_draw.clusterCount)
    {
        float3 p0 = g_vertices[PhongTessIndex(dtid * 3u + 0u)].position;
        float3 p1 = g_vertices[PhongTessIndex(dtid * 3u + 1u)].position;
        float3 p2 = g_vertices[PhongTessIndex(dtid * 3u + 2u)].position;

        if (!IsPhongTessPatchOffscreen(ObjectToClip(p0), ObjectToClip(p1), ObjectToClip(p2)))
        {
            // Object-space midpoints like the HS, so a shared edge gets the same factor on both sides.
            uint f0 = (uint)PhongTessEdgeFactor(ObjectToClip((p1 + p2) * 0.5f).w);
            uint f1 = (uint)PhongTessEdgeFactor(ObjectToClip((p2 + p0) * 0.5f).w);
            uint f2 = (uint)PhongTessEdgeFactor(ObjectToClip((p0 + p1) * 0.5f).w);
            // A zero edge factor drops the whole patch in hardware; do the same.
            if (f0 != 0u && f1 != 0u && f2 != 0u)
            {
                uint slot;
                InterlockedAdd(gs_count, 1u, slot);
                gs_payload.entries[slot] = uint2(dtid, f0 | (f1 << 8) | (f2 << 16));
            }
        }
    }

    GroupMemoryBarrierWithGroupSync();

    // D3D12 amplification shaders must call DispatchMesh exactly once on all paths.
    DispatchMesh(gs_count, 1u, 1u, gs_payload);
}
