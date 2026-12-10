#pragma once

#include <cstdint>

namespace SasamiEngine::inline Renderer::Simulation
{
    struct VoxelGridDesc
    {
        float origin[3] = { 0.0f, 0.0f, 0.0f };
        float voxelSize = 1.0f;
        uint32_t dimX = 0;
        uint32_t dimY = 0;
        uint32_t dimZ = 0;
    };
}
