#pragma once

#include "Renderer/GI/ReflectionProbeSet.h"
#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/RHI/RhiTypes.h"

namespace SasamiEngine::Renderer
{
    // RP-2: per-frame copies of ReflectionProbeGpuData (ReflectionProbeCB, b4) in one persistently mapped
    // upload buffer. Write() advances to the next of SLOTS slots; it assumes fewer than SLOTS writes are
    // in flight (3 frames x up to 2 views with the split editor view; not checked with a fence). DX12 only.
    class ReflectionProbeConstantRing
    {
    public:
        static constexpr uint32_t SLOTS = 8;
        static constexpr uint32_t SLOT_BYTES = (sizeof(ReflectionProbeGpuData) + 255u) & ~255u;

        bool Initialize(IRHIDevice& device);
        bool IsInitialized() const { return m_mapped != nullptr; }
        // Copies `data` into the next slot and returns its GPU address (0 when not initialized).
        RhiGpuAddress Write(const ReflectionProbeGpuData& data);

    private:
        Resource m_buffer;
        uint8_t* m_mapped = nullptr;
        uint32_t m_next = 0;
    };
}

namespace SasamiEngine { using namespace Renderer; }
