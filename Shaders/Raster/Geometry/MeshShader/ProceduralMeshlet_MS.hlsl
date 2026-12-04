// ProceduralMeshlet_MS.hlsl - Mesh shader of the GPU-generated terrain (render.procmesh).
// One group per meshlet chosen by ProceduralMeshlet_AS: 9x9 vertices evaluated from the height
// field and 8x8 quads = 128 triangles, all from the payload entry alone.
// Outputs the PSInput of MeshShaderGBuffer_PS (clusterInfo: x = meshlet id, y = LOD level + 1, so
// render.clusterdebug 1 colours meshlets and 2 colours LOD levels; +1 because ClusterDebugColor(0)
// is black).

#include "Raster/Geometry/MeshShader/MeshShader_Common.hlsli"
#include "Raster/Geometry/MeshShader/MeshShader_ClusterVertex.hlsli"
#include "Raster/Geometry/MeshShader/ProceduralMeshlet_Common.hlsli"

static const uint kProcVertexCount   = kProcVertsPerSide * kProcVertsPerSide;           // 81
static const uint kProcTriangleCount = 2u * kProcQuadsPerMeshlet * kProcQuadsPerMeshlet; // 128

// Height of an edge vertex of a tile with 'quadsPerTile' quads per side whose neighbour across that
// edge has 'neighbourQuads' (fewer). The vertex sits at quad index 'along' on the edge; it is moved
// onto the straight segment between the neighbour's two edge vertices, so both tiles share the
// same edge and no crack opens. Levels are powers of two, so the neighbour's vertices are vertices
// of this tile too and keep their own height (t = 0).
float StitchedHeight(float2 edgeOrigin, float2 edgeDir, uint along, uint quadsPerTile, uint neighbourQuads)
{
    uint  ratio = quadsPerTile / neighbourQuads;
    uint  a0    = (along / ratio) * ratio;
    float t     = float(along - a0) / float(ratio);
    float h0    = ProcHeight(edgeOrigin + edgeDir * (float(a0) / quadsPerTile));
    float h1    = ProcHeight(edgeOrigin + edgeDir * (float(a0 + ratio) / quadsPerTile));
    return lerp(h0, h1, t);
}

[numthreads(kProcTriangleCount, 1, 1)]
[outputtopology("triangle")]
void MS_ProceduralMeshlet(
    uint         gtid : SV_GroupThreadID,
    uint         gid  : SV_GroupID,
    in  payload  ProcPayload inPayload,
    out vertices PSInput     outVerts[kProcVertexCount],
    out indices  uint3       outPrims[kProcTriangleCount])
{
    uint entry     = inPayload.entries[gid];
    uint tileIndex = entry & 0xFFFFFu;
    uint sub       = (entry >> 20) & 0xFu;
    uint level     = (entry >> 24) & 0x3u;

    uint tiles = ProcTilesPerSide();
    int2 tile  = int2(tileIndex % tiles, tileIndex / tiles);
    uint n     = 1u << level;
    uint quadsPerTile = kProcQuadsPerMeshlet << level;

    SetMeshOutputCounts(kProcVertexCount, kProcTriangleCount);

    if (gtid < kProcVertexCount)
    {
        // Quad-grid coordinate of this vertex inside the tile, 0..quadsPerTile on each axis.
        uint2  q     = uint2(sub % n, sub / n) * kProcQuadsPerMeshlet +
                       uint2(gtid % kProcVertsPerSide, gtid / kProcVertsPerSide);
        float2 local = float2(tile) + float2(q) / quadsPerTile;
        float  h     = ProcHeight(local);

        // A vertex lies on at most one non-corner tile edge, and corners are on every level's grid.
        if (q.x == 0u && tile.x > 0)
        {
            uint nl = ProcTileLevel(tile - int2(1, 0));
            if (nl < level) h = StitchedHeight(float2(tile), float2(0.0f, 1.0f), q.y, quadsPerTile, kProcQuadsPerMeshlet << nl);
        }
        else if (q.x == quadsPerTile && tile.x + 1 < int(tiles))
        {
            uint nl = ProcTileLevel(tile + int2(1, 0));
            if (nl < level) h = StitchedHeight(float2(tile) + float2(1.0f, 0.0f), float2(0.0f, 1.0f), q.y, quadsPerTile, kProcQuadsPerMeshlet << nl);
        }
        else if (q.y == 0u && tile.y > 0)
        {
            uint nl = ProcTileLevel(tile - int2(0, 1));
            if (nl < level) h = StitchedHeight(float2(tile), float2(1.0f, 0.0f), q.x, quadsPerTile, kProcQuadsPerMeshlet << nl);
        }
        else if (q.y == quadsPerTile && tile.y + 1 < int(tiles))
        {
            uint nl = ProcTileLevel(tile + int2(0, 1));
            if (nl < level) h = StitchedHeight(float2(tile) + float2(0.0f, 1.0f), float2(1.0f, 0.0f), q.x, quadsPerTile, kProcQuadsPerMeshlet << nl);
        }

        float2 grad        = ProcHeightGradient(local);
        float3 localNormal = normalize(float3(-grad.x, 1.0f, -grad.y));
        float4 worldPos4   = mul(float4(local.x, h, local.y, 1.0f), g_draw.model);

        // Grass low, bare rock on the high ground.
        float  rock  = smoothstep(0.55f, 0.85f, h / kProcHeightAmplitude);
        float3 color = lerp(float3(0.24f, 0.38f, 0.14f), float3(0.46f, 0.42f, 0.36f), rock);

        PSInput o;
        o.position    = mul(worldPos4, g_viewProj);
        o.worldPos    = worldPos4.xyz;
        // Same normal transform as MakeVertex (MeshShader_ClusterVertex.hlsli).
        o.worldN      = normalize(mul((float3x3)g_draw.inverseModel, localNormal));
        o.color       = float4(color, 1.0f);
        o.uv          = local;
        o.lightPos    = float4(0.0f, 0.0f, 0.0f, 1.0f);
        o.clusterInfo = uint2(tileIndex * kProcMaxMeshletsPerTile + sub, level + 1u);
        outVerts[gtid] = o;
    }

    if (gtid < kProcTriangleCount)
    {
        // Two triangles per quad, clockwise seen from above (normal (b-a)x(c-a) = +y).
        uint quad = gtid >> 1;
        uint v00  = (quad / kProcQuadsPerMeshlet) * kProcVertsPerSide + (quad % kProcQuadsPerMeshlet);
        uint v10  = v00 + 1u;
        uint v01  = v00 + kProcVertsPerSide;
        uint v11  = v01 + 1u;
        outPrims[gtid] = (gtid & 1u) == 0u ? uint3(v00, v01, v10) : uint3(v10, v01, v11);
    }
}
