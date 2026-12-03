#pragma once

#include "Renderer/Config/AutoExposureSettings.h"
#include "Renderer/Frame/RendererFrameCoordinator.h"
#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Resources/RenderPipelineStateCache.h"

#include <array>
#include <chrono>

namespace SasamiEngine::Renderer
{
    // GPU-metered automatic exposure -- the photographic key of Reinhard, Stark, Shirley &
    // Ferwerda 2002 (eq. 1-2: L_avg = exp(mean log(delta + L)), exposure = key / L_avg) with the
    // exponential eye adaptation of UE's auto exposure.
    //
    // Record() draws AutoExposureMeter_PS over a GRID x GRID R32G32_FLOAT target (each texel the
    // sum of log luminance and the sample count of one SceneColor tile) and copies it into a
    // readback buffer of the frame's back-buffer slot. ReadAndAdapt() runs at the start of the
    // next ToneMapSceneColor that uses the same slot, after BeginFrame waited for that slot's fence,
    // so the value read is FRAME_SLOTS frames old (no extra GPU wait).
    //
    // Not a render-graph pass: it runs inside Renderer::ToneMapSceneColor, where SceneColor is
    // already in PIXEL_SHADER_RESOURCE. The meter target is private (rest state COPY_SOURCE).
    // DX12-only, like the rest of the tone map path. With split views (editor Both) both views feed
    // the same meter and the adaptation steps once per recorded view (known limitation).
    class AutoExposure
    {
    public:
        static constexpr UINT GRID = 16;
        static constexpr UINT SAMPLES_PER_TILE_AXIS = 8;
        static constexpr UINT FRAME_SLOTS = 4;
        static constexpr DXGI_FORMAT METER_FORMAT = DXGI_FORMAT_R32G32_FLOAT;

        bool EnsureResources(GraphicsDevice& device);
        bool IsReady() const { return m_meter.Get() != nullptr; }
        void Release();

        // Reads the slot's previous meter (if any) and moves the exposure toward its target.
        void ReadAndAdapt(UINT backIndex, const AutoExposureSettings& settings);

        // Records meter draw + copy. Expects the shared root signature and the SRV heap bound;
        // leaves viewport, render target and pipeline state changed.
        bool Record(CommandList& cmdList,
                    GpuDescriptorHandle sceneColorSrv,
                    RenderPipelineStateCache& pipelineStateCache,
                    RendererFrameCoordinator& frameCoordinator,
                    RendererFrameCoordinator::FrameContext& frame,
                    UINT backIndex);

        // Drops the adaptation state, so the next valid read jumps straight to its target.
        void Reset();

        bool HasExposure() const { return m_hasExposure; }
        float GetExposure() const { return m_exposure; }
        float GetTargetExposure() const { return m_targetExposure; }
        float GetAverageLuminance() const { return m_averageLuminance; }
        float GetSampleCount() const { return m_sampleCount; }
        uint64_t GetReadCount() const { return m_readCount; }

    private:
        Resource m_meter;
        DescriptorHeap m_rtvHeap;
        CpuDescriptorHandle m_rtv{};
        std::array<Resource, FRAME_SLOTS> m_readback{};
        std::array<void*, FRAME_SLOTS> m_mapped{};
        std::array<bool, FRAME_SLOTS> m_slotWritten{};

        bool m_hasExposure = false;
        float m_exposure = 1.0f;
        float m_targetExposure = 1.0f;
        float m_averageLuminance = 0.0f;
        float m_sampleCount = 0.0f;
        uint64_t m_readCount = 0;
        bool m_hasLastTime = false;
        std::chrono::steady_clock::time_point m_lastTime{};
    };
}

namespace SasamiEngine { using namespace Renderer; }
