// DeferredDecal_VS.hlsl -- the decal's unit box [-0.5, 0.5]^3, generated from SV_VertexID (36 vertices, no
// vertex buffer). Each face is (n, t, s) with cross(t, s) = n, and the corner order below makes every face
// clockwise seen from outside (this renderer's front face). The PSO culls front faces so the box still covers
// its pixels with the camera inside it (Persson 2011, "Volume Decals").

cbuffer DecalCB : register(b0)
{
    row_major float4x4 u_decalToClip; // decal unit box -> clip
    row_major float4x4 u_clipToWorld; // inverse view-projection (used by the PS)
    float4 u_decalColor;
    float4 u_decalMaterial;
    float4 u_worldToDecalX;
    float4 u_worldToDecalY;
    float4 u_worldToDecalZ;
    float4 u_cameraPos;
};

static const float3 kFaceN[6] = { float3( 1, 0, 0), float3(-1, 0, 0), float3(0,  1, 0),
                                  float3( 0,-1, 0), float3( 0, 0, 1), float3(0,  0,-1) };
static const float3 kFaceT[6] = { float3( 0, 1, 0), float3( 0, 0, 1), float3(0,  0, 1),
                                  float3( 1, 0, 0), float3( 1, 0, 0), float3(0,  1, 0) };
static const float3 kFaceS[6] = { float3( 0, 0, 1), float3( 0, 1, 0), float3(1,  0, 0),
                                  float3( 0, 0, 1), float3( 0, 1, 0), float3(1,  0, 0) };
static const float2 kCorner[6] = { float2(-1,-1), float2( 1,-1), float2( 1, 1),
                                   float2(-1,-1), float2( 1, 1), float2(-1, 1) };

float4 VSMain(uint vertexId : SV_VertexID) : SV_Position
{
    const uint face = vertexId / 6u;
    const float2 c = kCorner[vertexId % 6u];
    const float3 local = 0.5f * (kFaceN[face] + c.x * kFaceT[face] + c.y * kFaceS[face]);
    return mul(float4(local, 1.0f), u_decalToClip);
}
