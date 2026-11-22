// ReflectionProbeConstantRing.cpp
// RP-2: upload ring for the reflection probe constants.
#include "Renderer/GI/ReflectionProbeConstantRing.h"

#include "Foundation/Tools/DebugOutput.h"

#include "d3dx12.h"

#include <cstring>

namespace SasamiEngine::Render
{
    bool ReflectionProbeConstantRing::Initialize(IRHIDevice& device)
    {
        const CD3DX12_HEAP_PROPERTIES heap(D3D12_HEAP_TYPE_UPLOAD);
        const D3D12_RESOURCE_DESC desc = CD3DX12_RESOURCE_DESC::Buffer(static_cast<UINT64>(SLOT_BYTES) * SLOTS);
        if (FAILED(device.CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ,
                                                  nullptr, m_buffer))) {
            DebugLog("ReflectionProbeConstantRing::Initialize: buffer creation failed.\n");
            return false;
        }
        m_buffer.Get()->SetName(L"reflectionProbeConstants");
        void* mapped = nullptr;
        const D3D12_RANGE noRead{ 0, 0 };
        if (FAILED(m_buffer.Get()->Map(0, &noRead, &mapped)) || mapped == nullptr) {
            m_buffer.Reset();
            return false;
        }
        m_mapped = static_cast<uint8_t*>(mapped);
        return true;
    }

    RhiGpuAddress ReflectionProbeConstantRing::Write(const ReflectionProbeGpuData& data)
    {
        if (!m_mapped) {
            return 0;
        }
        const uint32_t slot = m_next;
        m_next = (m_next + 1) % SLOTS;
        std::memcpy(m_mapped + static_cast<size_t>(slot) * SLOT_BYTES, &data, sizeof(data));
        return m_buffer.GetGPUVirtualAddress() + static_cast<RhiGpuAddress>(slot) * SLOT_BYTES;
    }
}
