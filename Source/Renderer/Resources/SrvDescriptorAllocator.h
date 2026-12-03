#pragma once
#include "Renderer/RHI/GraphicsDevice.h"
#include <cstdint>

namespace SasamiEngine::Renderer::Resources
{
    class SrvDescriptorAllocator
    {
    public:
        bool Initialize(IRHIDevice& device, UINT capacity);

        bool Allocate(UINT count, CpuDescriptorHandle& outCpu, GpuDescriptorHandle& outGpu);

        UINT GetIndex(GpuDescriptorHandle handle) const;

        DescriptorHeap*       GetHeap()       { return &m_heap; }
        const DescriptorHeap* GetHeap() const { return &m_heap; }

        // Slots handed out so far (never freed) and the heap size; `render.srvheap` prints them.
        UINT GetUsedCount() const { return m_next; }
        UINT GetCapacity() const { return m_capacity; }

    private:
        IRHIDevice*    m_device   = nullptr;
        DescriptorHeap m_heap;
        UINT           m_capacity = 0u;
        UINT           m_next     = 0u;
    };
}

// Same reason as the Foundation headers: the directive sits on
// SasamiEngine so that anything nested under it finds these names by enclosing-namespace lookup.
namespace SasamiEngine { using namespace Renderer; }

namespace SasamiEngine::Renderer { using namespace Resources; }
