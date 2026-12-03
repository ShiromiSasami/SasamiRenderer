#ifndef SASAMI_MESH_SHADER_CLUSTER_VERTEX_HLSLI
#define SASAMI_MESH_SHADER_CLUSTER_VERTEX_HLSLI

// Cluster vertex fetch and transform shared by MeshShader_MS.hlsl and ClusterVertex_VS.hlsl
// (the mesh-shader-free path). Needs MeshShader_Common.hlsli (CameraCB / DrawCB) first.

struct Vertex
{
    float3 position;
    float3 normal;
    float4 color;
    float2 uv;
};

StructuredBuffer<Vertex> g_vertices         : register(t1);
// StructuredBuffer, not a typed Buffer<uint>: t2/t6 are bound as inline root descriptor SRVs
// (RenderPipelineStateCacheMeshShader.cpp) and root SRVs may only be raw or structured buffers.
StructuredBuffer<uint>   g_clusterVertices  : register(t2);
StructuredBuffer<uint>   g_clusterTriangles : register(t6);

// Must match MeshShaderGBuffer_PS.hlsl PSInput
struct PSInput
{
    float4 position : SV_POSITION;
    float3 worldN   : NORMAL;
    float2 uv       : TEXCOORD0;
    float4 color    : COLOR0;
    float4 lightPos : TEXCOORD1;
    float3 worldPos : TEXCOORD2;
    // Cluster provenance for the debug views (g_clusterDebugMode). nointerpolation because
    // these are integers and constant across the whole cluster.
    nointerpolation uint2 clusterInfo : TEXCOORD3; // x = absolute cluster index, y = owning group
};

// Build a PSInput from vertex 'vi', transformed with the current draw's model matrix (DrawCB, b1).
PSInput MakeVertex(uint vi)
{
    Vertex vert = g_vertices[vi];

    float4 worldPos4    = mul(float4(vert.position, 1.0f), g_draw.model);
    float3x3 normalMat  = (float3x3)g_draw.inverseModel;
    // Matrix-first so the normal gets transpose(inverse(model)); positions above use
    // the row-vector product on the other side.
    float3 worldNorm     = normalize(mul(normalMat, vert.normal));

    PSInput o;
    o.position = mul(worldPos4, g_viewProj);
    o.worldPos = worldPos4.xyz;
    o.worldN   = worldNorm;
    o.color    = vert.color;
    o.uv       = vert.uv;
    o.lightPos = float4(0.0f, 0.0f, 0.0f, 1.0f);
    o.clusterInfo = uint2(0u, 0u);
    return o;
}

#endif
