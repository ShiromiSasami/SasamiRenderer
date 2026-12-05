// ToonOutlineSkinned_VS.hlsl
// Inverted-hull outline for GPU-skinned meshes: ToonOutline_VS with SkinnedMesh_VS's skinning in
// front. Uses the skinned root signature (bone CB b3) and the 68-byte skinned vertex layout.
// Skinned meshes carry no smoothed outline normals, so the hull follows the skinned shading
// normal; split-normal hard edges can open small gaps (VRoid models are smooth-shaded).

cbuffer CameraCB : register(b0)
{
    row_major float4x4 u_mvp;
    row_major float4x4 u_world;
}

#include "Shared/Common/LightCB.hlsli"
#include "Shared/Common/NormalMatrix.hlsli"
#include "Raster/Toon/ToonOutlineWidth.hlsli"

cbuffer BoneCB : register(b3)
{
    row_major float4x4 u_boneMatrices[256];   // = Skeleton::kMaxBones
}

struct VSInput
{
    float3 position    : POSITION;
    float3 normal      : NORMAL;
    float4 color       : COLOR;
    float2 uv          : TEXCOORD;
    uint4  boneIndices : JOINTS_0;
    float4 boneWeights : WEIGHTS_0;
};

struct VSOutput
{
    float4 position : SV_POSITION;
};

VSOutput VSMain(VSInput input)
{
    VSOutput o;

    // Zero width: outlines off, same degenerate output as ToonOutline_VS.
    if (u_toonOutline.x <= 0.0)
    {
        o.position = float4(0.0, 0.0, -2.0, 1.0);
        return o;
    }

    const uint4 idx = input.boneIndices;
    const float4 w = input.boneWeights;
    float4 skinnedPos = 0.0;
    skinnedPos += w.x * mul(float4(input.position, 1.0), u_boneMatrices[idx.x]);
    skinnedPos += w.y * mul(float4(input.position, 1.0), u_boneMatrices[idx.y]);
    skinnedPos += w.z * mul(float4(input.position, 1.0), u_boneMatrices[idx.z]);
    skinnedPos += w.w * mul(float4(input.position, 1.0), u_boneMatrices[idx.w]);
    float3 skinnedN = 0.0;
    skinnedN += w.x * mul(input.normal, (float3x3)u_boneMatrices[idx.x]);
    skinnedN += w.y * mul(input.normal, (float3x3)u_boneMatrices[idx.y]);
    skinnedN += w.z * mul(input.normal, (float3x3)u_boneMatrices[idx.z]);
    skinnedN += w.w * mul(input.normal, (float3x3)u_boneMatrices[idx.w]);

    float4 worldPos = mul(skinnedPos, u_world);
    // Matrix-first mul: transpose(inverse(W)), see NormalMatrix.hlsli.
    const float3 worldN = normalize(mul(ComputeWorldToObject3x3(), skinnedN));
    worldPos.xyz += worldN * ToonOutlineWidth(worldPos);

    o.position = mul(worldPos, u_cameraPV);
    return o;
}
