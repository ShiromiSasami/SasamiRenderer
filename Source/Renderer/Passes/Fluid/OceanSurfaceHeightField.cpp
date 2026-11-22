#include "Renderer/Passes/Fluid/OceanSurfaceHeightField.h"

#include "Foundation/Tools/DebugOutput.h"

#include <algorithm>
#include <cmath>

namespace SasamiEngine::Render
{
    bool OceanSurfaceHeightField::Update(IRHIDevice& device, const float* heights, uint32_t side, float originX,
                                         float originZ, float cellSize, uint64_t frame)
    {
        if (!heights || side < 2 || cellSize <= 0.0f) {
            return false;
        }
        const uint64_t bytes = static_cast<uint64_t>(side) * side * sizeof(float);
        if (side != m_side) {
            // Slots still in flight may be read by the GPU; wait before replacing them.
            device.WaitForRhiIdle();
            Release(device);
            RhiBufferDesc desc{};
            desc.sizeInBytes = bytes;
            desc.strideInBytes = sizeof(float);
            desc.usage = RhiBufferUsageFlags::ShaderResource | RhiBufferUsageFlags::Structured;
            desc.memoryUsage = RhiMemoryUsage::CpuToGpu;
            desc.initialState = RhiResourceState::ShaderResource;
            for (uint32_t i = 0; i < kSlots; ++i) {
                m_slots[i] = device.CreateRhiBuffer(desc, heights);
                m_addresses[i] = m_slots[i].IsValid() ? device.GetRhiBufferGpuAddress(m_slots[i]) : 0;
                if (m_addresses[i] == 0) {
                    DebugLog("OceanSurfaceHeightField::Update: height buffer creation failed.\n");
                    Release(device);
                    return false;
                }
            }
            m_side = side;
        }
        const uint32_t target = (m_written && frame == m_lastFrame) ? m_current : (m_current + 1) % kSlots;
        if (!device.UpdateRhiBuffer(m_slots[target], 0, heights, bytes)) {
            return false;
        }
        m_current = target;
        m_lastFrame = frame;
        m_written = true;
        m_originX = originX;
        m_originZ = originZ;
        m_cellSize = cellSize;
        m_cpuHeights.assign(heights, heights + static_cast<size_t>(side) * side);
        return true;
    }

    bool OceanSurfaceHeightField::SampleHeight(float x, float z, float& height) const
    {
        height = 0.0f;
        if (m_side < 2 || m_cpuHeights.size() != static_cast<size_t>(m_side) * m_side) {
            return false;
        }
        const float gx = (x - m_originX) / m_cellSize;
        const float gz = (z - m_originZ) / m_cellSize;
        const float last = static_cast<float>(m_side - 1);
        if (!(gx >= 0.0f && gz >= 0.0f && gx <= last && gz <= last)) {
            return false;
        }
        const uint32_t x0 = (std::min)(static_cast<uint32_t>(gx), m_side - 2);
        const uint32_t z0 = (std::min)(static_cast<uint32_t>(gz), m_side - 2);
        const float fx = gx - static_cast<float>(x0);
        const float fz = gz - static_cast<float>(z0);
        const float* row0 = &m_cpuHeights[static_cast<size_t>(z0) * m_side];
        const float* row1 = row0 + m_side;
        const float a = row0[x0] + (row0[x0 + 1] - row0[x0]) * fx;
        const float b = row1[x0] + (row1[x0 + 1] - row1[x0]) * fx;
        height = a + (b - a) * fz;
        return true;
    }

    void OceanSurfaceHeightField::Release(IRHIDevice& device)
    {
        for (uint32_t i = 0; i < kSlots; ++i) {
            if (m_slots[i].IsValid()) {
                device.DestroyRhiResource(m_slots[i]);
            }
            m_slots[i] = {};
            m_addresses[i] = 0;
        }
        m_side = 0;
        m_current = 0;
        m_written = false;
        m_cpuHeights.clear();
    }
}
