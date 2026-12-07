// Voxel cloud (Nubis^3 style) in the frame, VoxelCloudRenderPass. Full-screen triangle (SmokeVolume_VS); each pixel
// marches the voxel cloud along its camera ray up to the scene depth and returns premultiplied
// (radiance, 1 - transmittance) for the ONE / INV_SRC_ALPHA blend over SceneColor. See VoxelCloud_March.hlsli.

#include "Effects/Volumetric/Cloud/VoxelCloud_March.hlsli"

Texture2D<float> g_sceneDepth : register(t7);

struct PSInput
{
    float4 position : SV_POSITION;
    float2 uv       : TEXCOORD0;
};

float4 PSMain(PSInput input) : SV_Target0
{
    const float2 ndcXY = float2(input.uv.x * 2.0f - 1.0f, 1.0f - input.uv.y * 2.0f);
    const float4 nearH = mul(float4(ndcXY, 1.0f, 1.0f), u_ray);  // reverse-Z: near = 1
    const float4 farH = mul(float4(ndcXY, 0.0f, 1.0f), u_ray);
    if (abs(nearH.w) < 1e-7f || abs(farH.w) < 1e-7f) {
        return float4(0.0f, 0.0f, 0.0f, 0.0f);
    }
    const float3 dir = normalize(farH.xyz / farH.w - nearH.xyz / nearH.w);
    const float3 cameraWorld = u_grid.xyz + u_camera.xyz * u_grid.w;

    float tLimit = 3.0e38f;
    const float sceneDepth = g_sceneDepth.Load(int3(input.position.xy, 0));
    if (sceneDepth > 0.0f) {  // reverse-Z: 0 = sky
        const float4 sceneH = mul(float4(ndcXY, sceneDepth, 1.0f), u_ray);
        if (abs(sceneH.w) > 1e-7f) {
            tLimit = dot(sceneH.xyz / sceneH.w - cameraWorld, dir) / u_grid.w;
        }
    }

    const float4 result = MarchVoxelCloud(u_camera.xyz, dir, VoxelCloudIgn(floor(input.position.xy)), tLimit);
    return float4(result.rgb, 1.0f - result.a);
}
