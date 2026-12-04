// ProceduralMeshlet_AS.hlsl - Amplification shader of the GPU-generated terrain (render.procmesh).
// One thread per terrain tile: choose the tile's LOD level, split it into (1 << level)^2 meshlets,
// frustum-cull each meshlet's bounding sphere and launch one MS group per survivor.
// Reads: b0=CameraCB, b1=DrawCB (ProceduralMeshlet_Common.hlsli). No buffers.

#include "Raster/Geometry/MeshShader/MeshShader_Common.hlsli"
#include "Raster/Geometry/MeshShader/ProceduralMeshlet_Common.hlsli"

groupshared uint        gs_count;
groupshared ProcPayload gs_payload;

[numthreads(kAsGroupSize, 1, 1)]
void AS_ProceduralMeshlet(uint dtid : SV_DispatchThreadID, uint gtid : SV_GroupThreadID)
{
    if (gtid == 0u)
    {
        gs_count = 0u;
    }
    GroupMemoryBarrierWithGroupSync();

    uint tiles = ProcTilesPerSide();
    if (dtid < g_draw.clusterCount)
    {
        int2  tile       = int2(dtid % tiles, dtid / tiles);
        uint  level      = ProcTileLevel(tile);
        uint  n          = 1u << level;
        float size       = 1.0f / n;
        float worldScale = ProcWorldScale();

        for (uint sub = 0u; sub < n * n; ++sub)
        {
            float2 lo = float2(tile) + float2(sub % n, sub / n) * size;
            float3 localCenter = float3(lo.x + 0.5f * size, 0.5f * kProcHeightAmplitude, lo.y + 0.5f * size);
            float3 worldCenter = mul(float4(localCenter, 1.0f), g_draw.model).xyz;
            if (IsSphereVisible(worldCenter, ProcBoundsRadius(size) * worldScale, g_viewProj))
            {
                uint slot;
                InterlockedAdd(gs_count, 1u, slot);
                gs_payload.entries[slot] = ProcPackEntry(dtid, sub, level);
            }
        }
    }

    GroupMemoryBarrierWithGroupSync();

    // D3D12 amplification shaders must call DispatchMesh exactly once on all paths.
    DispatchMesh(gs_count, 1u, 1u, gs_payload);
}
