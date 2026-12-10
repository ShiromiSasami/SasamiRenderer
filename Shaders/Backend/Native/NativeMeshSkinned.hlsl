// Vulkan native skinned mesh. Resources, PSInput and PSMain are shared with NativeMesh.hlsl through
// NativeMeshCommon.hlsli; this file keeps the bone matrices, the vertex input and VSMain.

// g_bones takes b0/space1 (Vulkan set=1, binding=0), so the per-frame constants move to
// b1/space1 (set=1, binding=1; see the skinned bone descriptor set layout in
// VulkanGraphicsDeviceSkinnedMesh.cpp, which carries both bindings).
#define NATIVE_MESH_FRAME_REGISTER b1
#include "NativeMeshCommon.hlsli"

// DXC's Vulkan register-shift table (ShaderCompilationService.cpp) only remaps space0;
// space1 registers pass through unshifted, so b0/space1 lands at Vulkan set=1, binding=0.
struct BoneMatrices
{
    row_major float4x4 boneMatrices[256];   // = Skeleton::kMaxBones
};
ConstantBuffer<BoneMatrices> g_bones : register(b0, space1);

struct VSInput
{
    float3 position    : POSITION;
    float3 normal      : NORMAL;
    float4 color       : COLOR;
    float2 uv          : TEXCOORD;
    uint4  boneIndices : JOINTS_0;
    float4 boneWeights : WEIGHTS_0;
};

float4 SkinPosition(float3 pos, uint4 idx, float4 w)
{
    float4 p = float4(pos, 1.0f);
    return w.x * mul(p, g_bones.boneMatrices[idx.x])
         + w.y * mul(p, g_bones.boneMatrices[idx.y])
         + w.z * mul(p, g_bones.boneMatrices[idx.z])
         + w.w * mul(p, g_bones.boneMatrices[idx.w]);
}

float3 SkinNormal(float3 n, uint4 idx, float4 w)
{
    return w.x * mul(n, (float3x3)g_bones.boneMatrices[idx.x])
         + w.y * mul(n, (float3x3)g_bones.boneMatrices[idx.y])
         + w.z * mul(n, (float3x3)g_bones.boneMatrices[idx.z])
         + w.w * mul(n, (float3x3)g_bones.boneMatrices[idx.w]);
}

PSInput VSMain(VSInput input)
{
    PSInput output;
    float4 skinnedPos = SkinPosition(input.position, input.boneIndices, input.boneWeights);
    float3 skinnedNormal = SkinNormal(input.normal, input.boneIndices, input.boneWeights);
    float4 worldPos = mul(skinnedPos, g_mesh.model);
    output.position = mul(worldPos, g_frame.viewProjection);
    output.normal = normalize(skinnedNormal);
    output.color = input.color * g_mesh.baseColor;
    output.uv = input.uv;
    output.worldPos = worldPos.xyz;
    output.worldN = normalize(mul(skinnedNormal, (float3x3)g_mesh.model));
    return output;
}
