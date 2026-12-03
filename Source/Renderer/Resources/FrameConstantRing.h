#pragma once

#include "Renderer/RHI/GraphicsDevice.h"

#include <cstdint>

namespace SasamiEngine::Renderer::Resources
{
    // One frame slot's constant-buffer rings: the camera CB (mvp, world, extra0..extra6 per slot) and
    // the bone CB (Skeleton::kMaxBones float4x4 per slot). Both are persistently mapped upload
    // buffers, rewound by Ensure*Buffers at the start of the frame and filled by Push*CB.
    // Lives in render-core so submitters and passes can push constants without depending on
    // the frame coordinator that owns the slots.
    class FrameConstantRing
    {
    public:
        // Creates the camera CB with one slot; the bone CB is created by the first EnsureBoneBuffers.
        bool Initialize(IRHIDevice& device);
        void Shutdown();

        void EnsureCameraBuffers(UINT requiredCount);
        D3D12_GPU_VIRTUAL_ADDRESS PushCameraCB(const float mvp[16], const float world[16]);
        D3D12_GPU_VIRTUAL_ADDRESS PushCameraCB(const float mvp[16],
                                               const float world[16],
                                               const float extra0[4],
                                               const float extra1[4],
                                               const float extra2[4],
                                               const float extra3[4] = nullptr,
                                               const float extra4[4] = nullptr,
                                               const float extra5[4] = nullptr,
                                               const float extra6[4] = nullptr);

        // Bone matrix CB ring buffer: each slot holds Skeleton::kMaxBones float4x4 matrices (16384 bytes at 256 bones)
        void EnsureBoneBuffers(UINT requiredCount);
        D3D12_GPU_VIRTUAL_ADDRESS PushBoneCB(const float* boneMatrices);

    private:
        IRHIDevice* m_device = nullptr;
        Resource m_cameraCB;
        uint8_t* m_cameraCBPtr = nullptr;
        UINT m_cameraCbCapacity = 0;
        UINT m_cameraCbCount = 0;
        Resource m_boneCB;
        uint8_t* m_boneCBPtr = nullptr;
        UINT m_boneCbCapacity = 0; // number of skinned object slots
        UINT m_boneCbCount = 0;
    };
}

namespace SasamiEngine { using namespace Renderer; }

namespace SasamiEngine::Renderer { using namespace Resources; }
