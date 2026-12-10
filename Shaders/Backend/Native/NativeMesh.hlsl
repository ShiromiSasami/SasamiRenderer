// Vulkan native static mesh. Resources, PSInput and PSMain are shared with NativeMeshSkinned.hlsl
// through NativeMeshCommon.hlsli; this file keeps only the vertex input and VSMain.
#include "NativeMeshCommon.hlsli"

struct VSInput
{
    float3 position : POSITION;
    float3 normal   : NORMAL;
    float4 color    : COLOR;
    float2 uv       : TEXCOORD;
};

PSInput VSMain(VSInput input)
{
    PSInput output;
    float4 worldPos = mul(float4(input.position, 1.0f), g_mesh.model);
    output.position = mul(worldPos, g_frame.viewProjection);
    output.normal = normalize(input.normal);
    output.color = input.color * g_mesh.baseColor;
    output.uv = input.uv;
    output.worldPos = worldPos.xyz;
    output.worldN = normalize(mul(input.normal, (float3x3)g_mesh.model));
    return output;
}
