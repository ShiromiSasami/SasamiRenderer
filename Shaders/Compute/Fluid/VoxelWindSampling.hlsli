//
// VoxelWindSampling.hlsli
// The projected voxel wind (voxel.wind.overlay) as SmokeVolume_CS and WaterFogSheet_CS add it to their
// ambient wind. C++ side: Render::VoxelWindFieldBinding / VoxelWindGridGpu (VoxelWindFieldBinding.h).
// The includer declares StructuredBuffer<float> g_sdf, g_u, g_v, g_w first (bound as root SRVs; while
// the field is inactive they may point at any valid buffer, they are not read) and includes this file
// after them. WindFieldSampling.hlsli is the same lattice code the wind particles use.
//

#include "Compute/Voxel/WindFieldSampling.hlsli"

// grid: origin xyz, voxel size. dims: cells xyz, w = 1 active / 0 off. params: x = 1 / voxel size, y = scale.
// Returns false (wind = 0) when the field is off or p lies outside its grid.
bool SampleVoxelWind(float4 grid, uint4 dims, float4 params, float3 p, out float3 wind)
{
    wind = float3(0.0f, 0.0f, 0.0f);
    if (dims.w == 0u)
    {
        return false;
    }
    WindFieldGrid sp;
    sp.origin = grid.xyz;
    sp.voxelSize = grid.w;
    sp.invVoxelSize = params.x;
    sp.dimX = dims.x;
    sp.dimY = dims.y;
    sp.dimZ = dims.z;
    if (!WindFieldContains(sp, p))
    {
        return false;
    }
    wind = WindFieldVelocity(sp, p) * params.y;
    return true;
}
