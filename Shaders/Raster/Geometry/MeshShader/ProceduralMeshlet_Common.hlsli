#ifndef SASAMI_PROCEDURAL_MESHLET_COMMON_HLSLI
#define SASAMI_PROCEDURAL_MESHLET_COMMON_HLSLI

// Procedural terrain built entirely on the GPU (render.procmesh, ClusterDrawSubmitter::DrawProcedural).
// No vertex or index buffer exists on the CPU: the amplification shader picks, per terrain tile, how
// many meshlets to launch (frustum cull + distance LOD), and the mesh shader evaluates the height
// field for each meshlet's vertices. Same split as the AS/MS pairs in Microsoft's
// DirectX-Graphics-Samples (D3D12MeshShaders) and the CDLOD quadtree terrain of Strugar 2009, but
// with a flat tile grid and edge stitching instead of geomorphing.
//
// Needs MeshShader_Common.hlsli first. DrawCB (b1) is reused: model places the terrain (local units:
// one tile = 1, y up, uniform scale), clusterCount = tile count, groupOffset = tiles per side.

static const uint  kProcQuadsPerMeshlet = 8u;   // 8x8 quads = 9x9 = 81 vertices, 128 triangles
static const uint  kProcVertsPerSide    = kProcQuadsPerMeshlet + 1u;
static const uint  kProcMaxLevel        = 2u;   // level L splits a tile into (1 << L)^2 meshlets
static const uint  kProcMaxMeshletsPerTile = 1u << (2u * kProcMaxLevel);
static const float kProcHeightAmplitude = 1.5f; // local units (tile = 1); heights lie in [0, amplitude]
static const float kProcTargetQuadPx    = 12.0f;

// Payload entry: tile index (bits 0..19), meshlet within the tile (20..23), level (24..25).
struct ProcPayload { uint entries[kAsGroupSize * kProcMaxMeshletsPerTile]; };

uint ProcPackEntry(uint tileIndex, uint sub, uint level) { return tileIndex | (sub << 20) | (level << 24); }

uint ProcTilesPerSide() { return g_draw.groupOffset; }

float ProcWorldScale() { return length(g_draw.model[0].xyz); }

// Height field in local units, a fixed sum of sines normalised to [0, kProcHeightAmplitude].
float ProcHeight(float2 p)
{
    float a = 0.30f * sin(0.37f * p.x + 0.6f) * cos(0.29f * p.y);
    float b = 0.15f * sin(0.83f * p.x - 0.71f * p.y + 1.3f);
    float c = 0.05f * sin(2.10f * p.x + 1.70f * p.y);
    return (0.5f + a + b + c) * kProcHeightAmplitude;
}

// Analytic d(height)/dx, d(height)/dz of ProcHeight.
float2 ProcHeightGradient(float2 p)
{
    float b = cos(0.83f * p.x - 0.71f * p.y + 1.3f);
    float c = cos(2.10f * p.x + 1.70f * p.y);
    float dx = 0.30f * 0.37f * cos(0.37f * p.x + 0.6f) * cos(0.29f * p.y) + 0.15f * 0.83f * b + 0.05f * 2.10f * c;
    float dz = -0.30f * 0.29f * sin(0.37f * p.x + 0.6f) * sin(0.29f * p.y) - 0.15f * 0.71f * b + 0.05f * 1.70f * c;
    return float2(dx, dz) * kProcHeightAmplitude;
}

// Bounding-sphere radius (local units) of a square of side 'size' spanning the full height range.
float ProcBoundsRadius(float size)
{
    float half = 0.5f * size;
    float halfH = 0.5f * kProcHeightAmplitude;
    return sqrt(2.0f * half * half + halfH * halfH);
}

// LOD level of a tile: enough quads per side that one quad projects to about kProcTargetQuadPx.
// The AS evaluates it for its own tiles and the MS for the neighbours it stitches to, so it may
// depend only on the tile and the view; precise keeps both stages computing the same value.
uint ProcTileLevel(int2 tile)
{
    precise float3 localCenter = float3(tile.x + 0.5f, 0.5f * kProcHeightAmplitude, tile.y + 0.5f);
    precise float3 worldCenter = mul(float4(localCenter, 1.0f), g_draw.model).xyz;
    precise float  worldScale  = ProcWorldScale();
    precise float  d           = max(distance(worldCenter, g_cameraPos) - ProcBoundsRadius(1.0f) * worldScale, g_zNear);
    precise float  quads       = worldScale / d * g_projScale / kProcTargetQuadPx;
    precise float  level       = ceil(log2(max(quads / kProcQuadsPerMeshlet, 1.0f)));
    return (uint)min(level, (float)kProcMaxLevel);
}

#endif
