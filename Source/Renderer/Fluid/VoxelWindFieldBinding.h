#pragma once

#include "Renderer/RHI/RhiTypes.h"

#include <cstdint>

namespace SasamiEngine::inline Renderer
{
    // The projected voxel wind of voxel.wind.overlay (ProjectedWindField uploaded as
    // Voxel::GpuWindFieldBuffers: SDF + MAC u / v / w structured float buffers) as the smoke sim and
    // the water fog sheet read it. Its velocity is ADDED to their ambient wind (smoke.wind) before the
    // usual relaxation toward the target velocity; outside the grid, or while invalid, nothing changes.
    // The buffers belong to the caller (Application::Debug::VoxelWindFluidLink), which clears the binding on the
    // Renderer and waits for the GPU before freeing them. DX12 only (root SRVs), like the buffers.
    struct VoxelWindFieldBinding
    {
        RhiGpuAddress buffers[4] = {0, 0, 0, 0};   // 0 sdf, 1 u, 2 v, 3 w (GpuWindFieldBuffers::Address)
        float    origin[3] = {0.0f, 0.0f, 0.0f};    // world position of the grid's min corner (m)
        float    voxelSize = 1.0f;                  // m
        uint32_t dims[3] = {0u, 0u, 0u};            // cells (the SDF lattice; u has dimX + 1 along x, ...)
        float    scale = 1.0f;                      // multiplies the sampled velocity

        bool IsValid() const
        {
            return buffers[0] != 0 && buffers[1] != 0 && buffers[2] != 0 && buffers[3] != 0
                && dims[0] > 0u && dims[1] > 0u && dims[2] > 0u && voxelSize > 0.0f;
        }
    };

    // 48 bytes in a constant buffer; Shaders/Compute/Fluid/VoxelWindSampling.hlsli reads it as
    // float4 grid (origin xyz, voxel size), uint4 dims (x, y, z, active), float4 params (1 / voxel, scale, 0, 0).
    struct VoxelWindGridGpu
    {
        float    grid[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        uint32_t dims[4] = {0u, 0u, 0u, 0u};
        float    params[4] = {1.0f, 1.0f, 0.0f, 0.0f};
    };
    static_assert(sizeof(VoxelWindGridGpu) == 48u);

    inline VoxelWindGridGpu PackVoxelWindGrid(const VoxelWindFieldBinding& binding)
    {
        VoxelWindGridGpu out;
        if (!binding.IsValid()) {
            return out;   // dims.w = 0: the shader skips the lookup
        }
        out.grid[0] = binding.origin[0];
        out.grid[1] = binding.origin[1];
        out.grid[2] = binding.origin[2];
        out.grid[3] = binding.voxelSize;
        out.dims[0] = binding.dims[0];
        out.dims[1] = binding.dims[1];
        out.dims[2] = binding.dims[2];
        out.dims[3] = 1u;
        out.params[0] = 1.0f / binding.voxelSize;
        out.params[1] = binding.scale;
        return out;
    }
}
