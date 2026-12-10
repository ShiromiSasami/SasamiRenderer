#pragma once

#include "Renderer/RHI/RhiDevice.h"
#include "Renderer/VirtualShadow/GpuVirtualShadowPageBuilder.h"
#include "Renderer/VirtualShadow/GpuVirtualShadowRasterizer.h"
#include "Renderer/VirtualShadow/VirtualShadowMapLayout.h"

#include <array>
#include <cstdint>
#include <functional>
#include <string>

namespace SasamiEngine::inline Renderer::VirtualShadow
{
    struct VirtualShadowFrameInput
    {
        RhiGpuDescriptorHandle sceneDepthSrv{};    // reverse-Z scene depth (Texture2D<float>), render size
        uint32_t width = 0;
        uint32_t height = 0;
        const float* invViewProjection = nullptr;  // camera clip -> world (row vectors)
        const float* cameraPos = nullptr;
        const float* lightForward = nullptr;       // direction the light travels
        float pixelAngle = 0.0f;                   // 2 * tan(fovY / 2) / height
    };

    // Stage VSM-V3b: the virtual shadow map of one frame on the graphics queue
    // (VirtualShadowPages_CS.hlsl CSClear -> CSMarkScene -> CSAllocate -> CSClearPool, then the scene
    // casters through VirtualShadowSceneRaster.hlsl, one call of drawCasters per clipmap level).
    // The pool stays the uint buffer of V3a, so V4 reads it as a StructuredBuffer and filters by hand.
    // Counters come back through a 4-slot readback ring three frames late (same assumption as
    // GpuBufferReadbackRing: fewer than 4 frames in flight, no fence check).
    //
    // Also owns the device-lifetime GpuVirtualShadowPageBuilder / Rasterizer of the one-shot
    // `render.vsm gpu|raster` checks (IRhiDevice cannot destroy pipelines).
    //
    // DX12-only debt: root descriptors need GetRhiBufferGpuAddress, like the V2/V3a classes.
    class VirtualShadowFrameRenderer
    {
    public:
        static constexpr uint32_t RING_SIZE = 4;
        static constexpr uint32_t READ_LAG = 3;

        // Draws the scene's casters for one level with `viewProjection` (world -> level clip); the
        // pipeline, page table, pool and level constants are bound by Record.
        using DrawCasters = std::function<void(uint32_t levelIndex, const float viewProjection[16])>;

        struct Status
        {
            uint64_t frames = 0;
            bool countersValid = false;            // false until READ_LAG frames were recorded
            uint32_t geometryPixels = 0;
            uint32_t outOfRangePixels = 0;
            uint32_t requested = 0;
            uint32_t mapped = 0;
            std::array<uint32_t, VSM_MAX_LEVELS> levelRequested{};
            uint32_t levelsDrawn = 0;              // of the last recorded frame
            double cpuRecordMs = 0.0;              // last recorded frame, casters included
        };

        bool Initialize(IRhiDevice& device, std::string& outError);
        bool IsInitialized() const { return m_device != nullptr; }
        void Shutdown();

        bool Record(IRhiCommandEncoder& enc, const VirtualShadowFrameInput& input, const DrawCasters& drawCasters);

        // Called when the frame path is turned back on: counters from before say nothing about the view now.
        void ResetStatus() { m_status = {}; }
        const Status& GetStatus() const { return m_status; }
        const VirtualShadowSettings& Settings() const { return m_settings; }
        std::string DescribeStatus() const;

        GpuVirtualShadowPageBuilder& PageBuilder() { return m_pageBuilder; }
        GpuVirtualShadowRasterizer& Rasterizer() { return m_rasterizer; }

        ~VirtualShadowFrameRenderer() { Shutdown(); }

    private:
        bool CreatePipelines(std::string& outError);
        bool CreateBuffers(std::string& outError);
        void ReadLaggedCounters();

        IRhiDevice* m_device = nullptr;
        VirtualShadowSettings m_settings{};
        RhiPipelineLayoutHandle m_computeLayout{};
        RhiPipelineHandle m_clearPipeline{};
        RhiPipelineHandle m_markScenePipeline{};
        RhiPipelineHandle m_allocatePipeline{};
        RhiPipelineHandle m_clearPoolPipeline{};
        RhiPipelineLayoutHandle m_rasterLayout{};
        RhiPipelineHandle m_rasterPipeline{};

        std::array<RhiBufferHandle, RING_SIZE> m_uploadRing{};    // params at 0, level data at LEVEL_DATA_OFFSET
        std::array<RhiBufferHandle, RING_SIZE> m_readbackRing{};  // VSM_COUNTER_COUNT uints
        RhiBufferHandle m_levelConstants{};                       // per level: 256 bytes { level, poolPagesPerAxis }
        RhiBufferHandle m_flags{};
        RhiBufferHandle m_pageTable{};
        RhiBufferHandle m_counters{};
        RhiBufferHandle m_pool{};

        Status m_status{};

        GpuVirtualShadowPageBuilder m_pageBuilder;
        GpuVirtualShadowRasterizer m_rasterizer;
    };
}
