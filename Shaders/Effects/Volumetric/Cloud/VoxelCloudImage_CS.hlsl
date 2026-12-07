// Voxel cloud image for the CPU comparison (`cloud.voxel compare`, GpuVoxelCloudMarcher): one thread per pixel with the
// CPU marcher's camera rays (RenderVoxelCloudImage) and no scene depth. Writes (radiance, transmittance) per pixel,
// top row first; the CPU composites the sky behind it with the same code as the CPU image.

#include "Effects/Volumetric/Cloud/VoxelCloud_March.hlsli"

RWStructuredBuffer<float4> g_output : register(u0);

[numthreads(8, 8, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    const uint width = (uint)u_ray[3].x;
    const uint height = (uint)u_ray[3].y;
    if (id.x >= width || id.y >= height) {
        return;
    }
    const float ndcX = 2.0f * ((float)id.x + 0.5f) / (float)width - 1.0f;
    const float ndcY = 1.0f - 2.0f * ((float)id.y + 0.5f) / (float)height;
    const float3 dir = normalize(u_ray[2].xyz + u_ray[0].xyz * ndcX + u_ray[1].xyz * ndcY);
    g_output[id.y * width + id.x] = MarchVoxelCloud(u_camera.xyz, dir, VoxelCloudIgn(float2(id.xy)), 3.0e38f);
}
