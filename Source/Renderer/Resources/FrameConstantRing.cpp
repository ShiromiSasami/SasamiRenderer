#include "Renderer/Resources/FrameConstantRing.h"

#include <cstdio>
#include <cstring>

#include "Common/Tools/DebugOutput.h"
#include "Renderer/Structures/Skeleton.h"
#include "Renderer/Utilities/ResourceUploadUtility.h"

namespace
{
    // One bone CB slot: Skeleton::kMaxBones float4x4 (256 bones = 16384 bytes, a multiple of 256; the
    // shaders' BoneCB arrays must have the same length).
    constexpr UINT kBoneSlotBytes = SasamiEngine::Renderer::Skeleton::kMaxBones * 16u * sizeof(float);
    static_assert(kBoneSlotBytes % 256u == 0, "CBV addresses must be 256-byte aligned");

    struct CameraCBData
    {
        float mvp[16];
        float world[16];
        float extra0[4];
        float extra1[4];
        float extra2[4];
        float extra3[4];
        float extra4[4];
        float extra5[4];
        float extra6[4];
    };

    constexpr UINT kCameraCbSize = (sizeof(CameraCBData) + 255u) & ~255u;

    void CopyOrZero(float (&dst)[4], const float src[4])
    {
        if (src) {
            std::memcpy(dst, src, sizeof(dst));
        } else {
            std::memset(dst, 0, sizeof(dst));
        }
    }
}

namespace SasamiEngine::Renderer::Resources
{
    bool FrameConstantRing::Initialize(IRHIDevice& device)
    {
        m_device = &device;
        if (!ResourceUploadUtility::CreateUploadBuffer(device,
                                                       kCameraCbSize,
                                                       m_cameraCB,
                                                       reinterpret_cast<void**>(&m_cameraCBPtr))) {
            return false;
        }
        m_cameraCbCapacity = 1;
        m_cameraCbCount = 0;
        return true;
    }

    void FrameConstantRing::Shutdown()
    {
        if (m_cameraCB.IsValid() && m_cameraCBPtr) {
            m_cameraCB->Unmap(0, nullptr);
            m_cameraCBPtr = nullptr;
            m_cameraCbCapacity = 0;
            m_cameraCbCount = 0;
        }
        if (m_boneCB.IsValid() && m_boneCBPtr) {
            m_boneCB->Unmap(0, nullptr);
        }
        m_cameraCB.Reset();
        m_boneCB.Reset();
        m_boneCBPtr = nullptr;
        m_boneCbCapacity = 0;
        m_boneCbCount = 0;
        m_device = nullptr;
    }

    void FrameConstantRing::EnsureCameraBuffers(UINT requiredCount)
    {
        if (!m_device) {
            return;
        }

        const UINT needed = (requiredCount > 0) ? requiredCount : 1u;
        if (m_cameraCB.IsValid() &&
            m_cameraCBPtr &&
            m_cameraCbCapacity >= needed) {
            m_cameraCbCount = 0;
            return;
        }

        UINT newCapacity = (m_cameraCbCapacity > 0) ? m_cameraCbCapacity : 1u;
        while (newCapacity < needed) {
            newCapacity *= 2u;
        }

        if (m_cameraCB.IsValid() && m_cameraCBPtr) {
            m_cameraCB->Unmap(0, nullptr);
            m_cameraCBPtr = nullptr;
        }
        m_cameraCB.Reset();
        m_cameraCbCapacity = 0;
        m_cameraCbCount = 0;

        if (!ResourceUploadUtility::CreateUploadBuffer(*m_device,
                                                       static_cast<UINT64>(kCameraCbSize) * static_cast<UINT64>(newCapacity),
                                                       m_cameraCB,
                                                       reinterpret_cast<void**>(&m_cameraCBPtr))) {
            DebugLog("FrameConstantRing::EnsureCameraBuffers: Camera CB grow failed.\n");
            return;
        }
        m_cameraCbCapacity = newCapacity;
    }

    D3D12_GPU_VIRTUAL_ADDRESS FrameConstantRing::PushCameraCB(const float mvp[16], const float world[16])
    {
        return PushCameraCB(mvp, world, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    }

    D3D12_GPU_VIRTUAL_ADDRESS FrameConstantRing::PushCameraCB(const float mvp[16],
                                                              const float world[16],
                                                              const float extra0[4],
                                                              const float extra1[4],
                                                              const float extra2[4],
                                                              const float extra3[4],
                                                              const float extra4[4],
                                                              const float extra5[4],
                                                              const float extra6[4])
    {
        if (!m_cameraCB.IsValid() || !m_cameraCBPtr || m_cameraCbCapacity == 0) {
            return 0;
        }

        UINT slot = m_cameraCbCount;
        if (slot >= m_cameraCbCapacity) {
            slot = m_cameraCbCapacity - 1;
            static int sOverflowLogCount = 0;
            if (sOverflowLogCount < 20) {
                ++sOverflowLogCount;
                char buf[160];
                std::snprintf(buf, sizeof(buf),
                              "[DIAG] PushCameraCB overflow: count=%u capacity=%u (clamped to slot %u)\n",
                              m_cameraCbCount, m_cameraCbCapacity, slot);
                DebugLog(buf);
            }
        } else {
            ++m_cameraCbCount;
        }

        CameraCBData* dst = reinterpret_cast<CameraCBData*>(
            m_cameraCBPtr + static_cast<size_t>(kCameraCbSize) * static_cast<size_t>(slot));
        std::memcpy(dst->mvp, mvp, sizeof(dst->mvp));
        std::memcpy(dst->world, world, sizeof(dst->world));
        CopyOrZero(dst->extra0, extra0);
        CopyOrZero(dst->extra1, extra1);
        CopyOrZero(dst->extra2, extra2);
        CopyOrZero(dst->extra3, extra3);
        CopyOrZero(dst->extra4, extra4);
        CopyOrZero(dst->extra5, extra5);
        CopyOrZero(dst->extra6, extra6);

        return m_cameraCB->GetGPUVirtualAddress() + static_cast<UINT64>(kCameraCbSize) * static_cast<UINT64>(slot);
    }

    void FrameConstantRing::EnsureBoneBuffers(UINT requiredCount)
    {
        if (!m_device) return;

        const UINT needed = (requiredCount > 0) ? requiredCount : 1u;

        if (m_boneCB.IsValid() && m_boneCBPtr && m_boneCbCapacity >= needed) {
            m_boneCbCount = 0;
            return;
        }

        UINT newCapacity = (m_boneCbCapacity > 0) ? m_boneCbCapacity : 4u;
        while (newCapacity < needed) newCapacity *= 2u;

        if (m_boneCB.IsValid() && m_boneCBPtr) {
            m_boneCB->Unmap(0, nullptr);
            m_boneCBPtr = nullptr;
        }
        m_boneCB.Reset();
        m_boneCbCapacity = 0;
        m_boneCbCount    = 0;

        if (!ResourceUploadUtility::CreateUploadBuffer(*m_device,
                                                       static_cast<UINT64>(kBoneSlotBytes) * static_cast<UINT64>(newCapacity),
                                                       m_boneCB,
                                                       reinterpret_cast<void**>(&m_boneCBPtr))) {
            DebugLog("FrameConstantRing::EnsureBoneBuffers: bone CB grow failed.\n");
            return;
        }
        m_boneCbCapacity = newCapacity;
    }

    D3D12_GPU_VIRTUAL_ADDRESS FrameConstantRing::PushBoneCB(const float* boneMatrices)
    {
        if (!m_boneCB.IsValid() || !m_boneCBPtr || m_boneCbCapacity == 0) return 0;

        UINT slot = m_boneCbCount;
        if (slot >= m_boneCbCapacity) {
            slot = m_boneCbCapacity - 1;
        } else {
            ++m_boneCbCount;
        }

        uint8_t* dst = m_boneCBPtr + static_cast<size_t>(kBoneSlotBytes) * slot;
        std::memcpy(dst, boneMatrices, kBoneSlotBytes);

        return m_boneCB->GetGPUVirtualAddress() + static_cast<UINT64>(kBoneSlotBytes) * slot;
    }
}
