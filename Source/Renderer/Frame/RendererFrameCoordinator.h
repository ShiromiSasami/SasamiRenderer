#pragma once

#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Resources/FrameConstantRing.h"
#include "Renderer/Resources/RenderPipelineStateCache.h"
#include "Renderer/Scene/LightSystem.h"

#include <functional>
#include <vector>

namespace SasamiEngine::Renderer::Frame
{
    class RendererFrameCoordinator
    {
    public:
        struct FrameContext
        {
            CommandAllocator cmdAllocator;
            FrameConstantRing constants; // camera / bone CB rings, handed to render-core submitters
            LightSystem::FrameResources light;
            UINT64 fenceValue = 0;
        };

        using AllocateSrvRangeCallback = std::function<bool(UINT count,
                                                            CpuDescriptorHandle& outCpu,
                                                            GpuDescriptorHandle& outGpu)>;

        bool Initialize(IRHIDevice& device,
                        RenderPipelineStateCache& pipelineStateCache,
                        LightSystem& lightSystem,
                        UINT frameCount,
                        const AllocateSrvRangeCallback& allocateSrvRange);

        void Shutdown(LightSystem& lightSystem);

        bool BeginFrame(UINT frameIndex, CommandList*& outCmdList);
        void SignalFrame(UINT frameIndex);
        UINT64 SignalQueueFence();
        bool IsFenceComplete(UINT64 fenceValue) const;
        void ResetFrameFenceValues();

        FrameContext* GetFrameContext(UINT frameIndex);
        const FrameContext* GetFrameContext(UINT frameIndex) const;

        // Forward to frame.constants (FrameConstantRing) for callers that hold the coordinator.
        void EnsureCameraBuffers(FrameContext& frame, UINT requiredCount) { frame.constants.EnsureCameraBuffers(requiredCount); }
        D3D12_GPU_VIRTUAL_ADDRESS PushCameraCB(FrameContext& frame, const float mvp[16], const float world[16])
        {
            return frame.constants.PushCameraCB(mvp, world);
        }

        void EnsureBoneBuffers(FrameContext& frame, UINT requiredCount) { frame.constants.EnsureBoneBuffers(requiredCount); }
        D3D12_GPU_VIRTUAL_ADDRESS PushBoneCB(FrameContext& frame, const float* boneMatrices)
        {
            return frame.constants.PushBoneCB(boneMatrices);
        }
        D3D12_GPU_VIRTUAL_ADDRESS PushCameraCB(FrameContext& frame,
                                               const float mvp[16],
                                               const float world[16],
                                               const float extra0[4],
                                               const float extra1[4],
                                               const float extra2[4],
                                               const float extra3[4] = nullptr,
                                               const float extra4[4] = nullptr,
                                               const float extra5[4] = nullptr,
                                               const float extra6[4] = nullptr)
        {
            return frame.constants.PushCameraCB(mvp, world, extra0, extra1, extra2, extra3, extra4, extra5, extra6);
        }

    private:
        bool WaitForFrameFence(UINT frameIndex);

        IRHIDevice* m_device = nullptr;
        RenderPipelineStateCache* m_pipelineStateCache = nullptr;

        std::vector<FrameContext> m_frames;
        CommandList m_mainCommandList;
        bool m_mainCommandListReady = false;

        ComPtr<ID3D12Fence> m_frameFence;
        HANDLE m_frameFenceEvent = nullptr;
        UINT64 m_nextFenceValue = 1;
    };
}

// Same reason as the Foundation headers: the directive sits on
// SasamiEngine so that anything nested under it finds these names by enclosing-namespace lookup.
namespace SasamiEngine { using namespace Renderer; }

namespace SasamiEngine::Renderer { using namespace Frame; }
