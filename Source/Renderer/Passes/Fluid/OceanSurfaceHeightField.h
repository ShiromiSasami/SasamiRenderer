#pragma once

#include "Renderer/RHI/GraphicsDevice.h"

#include <cstdint>
#include <vector>

namespace SasamiEngine::inline Renderer
{
    // Water surface heights of the CPU-animated ocean on a square grid, for passes that need to know where the
    // water is at a receiver (DeferredLighting_PS caustics, stage 4e-2). side^2 floats, row-major in z, grid point
    // (xi, zi) at (originX + xi * cellSize, originZ + zi * cellSize). The heights are the displaced vertex heights
    // of the undisplaced grid point, i.e. the Gerstner horizontal shift is ignored (error ~ Q A, a few cm here).
    // Dry points carry a height below the bed, so "below the surface" is false for them.
    // Kept in kSlots CpuToGpu structured buffers so the CPU never rewrites one an in-flight frame reads.
    class OceanSurfaceHeightField
    {
    public:
        static constexpr uint32_t kSlots = 4;

        // Writes the heights into the next slot (a second call in the same `frame` rewrites the current one).
        // A side change waits for the GPU and recreates the slots.
        bool Update(IRHIDevice& device, const float* heights, uint32_t side, float originX, float originZ,
                    float cellSize, uint64_t frame);
        // Destroys the slots. The GPU must be idle.
        void Release(IRHIDevice& device);

        // Bilinear height at world xz from the CPU copy of the last Update; false outside the grid or without data.
        bool SampleHeight(float x, float z, float& height) const;

        bool HasData() const { return m_side != 0; }
        RhiGpuAddress CurrentAddress() const { return m_side != 0 ? m_addresses[m_current] : 0; }
        uint32_t Side() const { return m_side; }
        float OriginX() const { return m_originX; }
        float OriginZ() const { return m_originZ; }
        float CellSize() const { return m_cellSize; }

    private:
        RhiBufferHandle m_slots[kSlots]{};
        RhiGpuAddress   m_addresses[kSlots]{};
        uint32_t m_current = 0;
        uint32_t m_side = 0;
        uint64_t m_lastFrame = 0;
        bool     m_written = false;
        float    m_originX = 0.0f;
        float    m_originZ = 0.0f;
        float    m_cellSize = 1.0f;
        std::vector<float> m_cpuHeights;   // copy of the last upload, for camera-in-water tests
    };
}
