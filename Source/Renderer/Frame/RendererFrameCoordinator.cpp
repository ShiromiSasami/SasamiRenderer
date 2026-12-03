#include "Renderer/Frame/RendererFrameCoordinator.h"

#include <windows.h>

#include "Common/Tools/DebugOutput.h"

namespace SasamiEngine::Renderer::Frame
{
    bool RendererFrameCoordinator::Initialize(IRHIDevice& device,
                                              RenderPipelineStateCache& pipelineStateCache,
                                              LightSystem& lightSystem,
                                              UINT frameCount,
                                              const AllocateSrvRangeCallback& allocateSrvRange)
    {
        if (frameCount == 0) {
            DebugLogDialog("RendererFrameCoordinator::Initialize: frameCount must be greater than zero.\n", L"Sasami Engine Initialize Error", MB_OK | MB_ICONERROR);
            return false;
        }

        m_device = &device;
        m_pipelineStateCache = &pipelineStateCache;

        m_frames.clear();
        m_frames.resize(frameCount);

        for (UINT i = 0; i < frameCount; ++i) {
            auto& frame = m_frames[i];

            HRESULT hr = m_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, frame.cmdAllocator);
            if (FAILED(hr)) {
                DebugLogDialog("RendererFrameCoordinator::Initialize: CreateCommandAllocator failed.\n", L"Sasami Engine Initialize Error", MB_OK | MB_ICONERROR);
                return false;
            }

            if (!frame.constants.Initialize(*m_device)) {
                DebugLogDialog("RendererFrameCoordinator::Initialize: Camera CB creation failed.\n", L"Sasami Engine Initialize Error", MB_OK | MB_ICONERROR);
                return false;
            }

            if (!lightSystem.InitializeFrameResources(frame.light, allocateSrvRange)) {
                return false;
            }

            frame.fenceValue = 0;
        }

        HRESULT hr = m_device->CreateCommandList(0,
                                                 D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                 m_frames[0].cmdAllocator,
                                                 &m_pipelineStateCache->GetPipelineState(),
                                                 m_mainCommandList);
        if (FAILED(hr)) {
            DebugLogDialog("RendererFrameCoordinator::Initialize: Main command list creation failed.\n", L"Sasami Engine Initialize Error", MB_OK | MB_ICONERROR);
            return false;
        }
        m_mainCommandList.Close();
        m_mainCommandListReady = true;

        hr = m_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, m_frameFence.GetAddressOf());
        if (FAILED(hr)) {
            DebugLogDialog("RendererFrameCoordinator::Initialize: Frame fence creation failed.\n", L"Sasami Engine Initialize Error", MB_OK | MB_ICONERROR);
            return false;
        }

        m_frameFenceEvent = CreateEvent(nullptr, FALSE, FALSE, nullptr);
        if (!m_frameFenceEvent) {
            DebugLogDialog("RendererFrameCoordinator::Initialize: Frame fence event creation failed.\n", L"Sasami Engine Initialize Error", MB_OK | MB_ICONERROR);
            return false;
        }

        return true;
    }

    void RendererFrameCoordinator::Shutdown(LightSystem& lightSystem)
    {
        for (auto& frame : m_frames) {
            frame.constants.Shutdown();
            lightSystem.ShutdownFrameResources(frame.light);
        }
        m_frames.clear();

        if (m_frameFenceEvent) {
            CloseHandle(m_frameFenceEvent);
            m_frameFenceEvent = nullptr;
        }

        m_frameFence.Reset();
        m_mainCommandList = {};
        m_mainCommandListReady = false;
        m_nextFenceValue = 1;
        m_pipelineStateCache = nullptr;
        m_device = nullptr;
    }

    RendererFrameCoordinator::FrameContext* RendererFrameCoordinator::GetFrameContext(UINT frameIndex)
    {
        if (frameIndex >= m_frames.size()) {
            return nullptr;
        }
        return &m_frames[frameIndex];
    }

    const RendererFrameCoordinator::FrameContext* RendererFrameCoordinator::GetFrameContext(UINT frameIndex) const
    {
        if (frameIndex >= m_frames.size()) {
            return nullptr;
        }
        return &m_frames[frameIndex];
    }

    bool RendererFrameCoordinator::WaitForFrameFence(UINT frameIndex)
    {
        if (!m_frameFence || frameIndex >= m_frames.size()) {
            return false;
        }

        const UINT64 fenceValue = m_frames[frameIndex].fenceValue;
        if (fenceValue == 0) {
            return true;
        }

        if (m_frameFence->GetCompletedValue() < fenceValue) {
            if (!m_frameFenceEvent ||
                FAILED(m_frameFence->SetEventOnCompletion(fenceValue, m_frameFenceEvent))) {
                return false;
            }
            const DWORD waitResult = WaitForSingleObject(m_frameFenceEvent, INFINITE);
            if (waitResult != WAIT_OBJECT_0) {
                return false;
            }
        }
        return true;
    }

    bool RendererFrameCoordinator::BeginFrame(UINT frameIndex, CommandList*& outCmdList)
    {
        outCmdList = nullptr;
        if (frameIndex >= m_frames.size() || !m_mainCommandListReady || !m_pipelineStateCache) {
            return false;
        }

        if (!WaitForFrameFence(frameIndex)) {
            DebugLog("RendererFrameCoordinator::BeginFrame: frame fence wait failed.\n");
            return false;
        }

        HRESULT hr = m_frames[frameIndex].cmdAllocator.Reset();
        if (FAILED(hr)) {
            DebugLog("RendererFrameCoordinator::BeginFrame: Failed to reset command allocator.\n");
            return false;
        }

        hr = m_mainCommandList.Reset(m_frames[frameIndex].cmdAllocator, &m_pipelineStateCache->GetPipelineState());
        if (FAILED(hr)) {
            DebugLog("RendererFrameCoordinator::BeginFrame: Failed to reset command list.\n");
            return false;
        }

        outCmdList = &m_mainCommandList;
        return true;
    }

    void RendererFrameCoordinator::SignalFrame(UINT frameIndex)
    {
        if (!m_frameFence || !m_device || frameIndex >= m_frames.size()) {
            return;
        }

        const UINT64 fenceValue = m_nextFenceValue++;
        HRESULT hr = m_device->GetCommandQueue().Signal(m_frameFence.Get(), fenceValue);
        if (SUCCEEDED(hr)) {
            m_frames[frameIndex].fenceValue = fenceValue;
        }
    }

    UINT64 RendererFrameCoordinator::SignalQueueFence()
    {
        if (!m_frameFence || !m_device) {
            return 0;
        }

        const UINT64 fenceValue = m_nextFenceValue++;
        const HRESULT hr = m_device->GetCommandQueue().Signal(m_frameFence.Get(), fenceValue);
        if (FAILED(hr)) {
            return 0;
        }

        return fenceValue;
    }

    bool RendererFrameCoordinator::IsFenceComplete(UINT64 fenceValue) const
    {
        if (!m_frameFence || fenceValue == 0) {
            return true;
        }

        return m_frameFence->GetCompletedValue() >= fenceValue;
    }

    void RendererFrameCoordinator::ResetFrameFenceValues()
    {
        for (auto& frame : m_frames) {
            frame.fenceValue = 0;
        }
    }
}
