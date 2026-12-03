#pragma once

#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"

#include <cstdint>

namespace SasamiEngine::Renderer
{
    // Temporal accumulation of the particle volume ray march, so the per-pixel start offset (interleaved
    // gradient noise, Jimenez 2014) can change every frame and average out instead of staying as a fixed grain.
    // There is no TAA in the renderer, so the volume keeps its own history, like the reprojected cloud
    // accumulation of Schneider 2015 (Horizon Zero Dawn):
    //   march   (CS) -> current premultiplied colour + coverage, and the coverage-weighted mean hit distance
    //   resolve (CS) -> reproject the history with that distance and last frame's view-projection, clamp it to
    //                   the 3x3 min/max of the current colours (Karis 2014, "High Quality Temporal Supersampling"),
    //                   lerp(history, current, blend)
    //   composite (PS) -> blend the resolved colour over the bound SceneColor target (ONE / INV_SRC_ALPHA)
    // Every image is a structured buffer (RGBA as 4 halves in a uint2) bound as an inline root SRV / UAV, so no
    // descriptor heap is needed beyond the frame's (the scene depth table). DX12-only like the pass.
    class ParticleVolumeTemporal
    {
    public:
        bool Initialize(IRHIDevice& device);
        void Shutdown();
        bool IsInitialized() const { return m_device != nullptr; }
        // The next Record starts from the current frame alone.
        void ResetHistory() { m_historyValid = false; }

        // Records march, resolve and composite. `marchCbGpu` is the ParticleVolumeCB of the pass (extra6.x holds
        // the jitter frame index), `cellsGpu` the float4 grid, `depthSrv` the scene depth table. The SceneColor
        // render target, viewport and scissor must already be bound (the composite draws into it).
        bool Record(IRhiCommandEncoder& enc, const RenderPassFrameInputs& inputs, RhiGpuAddress marchCbGpu,
                    RhiGpuAddress cellsGpu, float blend);

        uint32_t Width() const { return m_width; }
        uint32_t Height() const { return m_height; }

    private:
        static constexpr uint32_t RING_SIZE = 4;  // constant slots, as the pass: fewer than 4 frames in flight
        static constexpr float TELEPORT_DISTANCE = 5.0f;  // metres the camera may move per frame and keep history

        bool CreatePipelines();
        bool EnsureTargets(uint32_t width, uint32_t height);
        void DestroyTargets();

        IRHIDevice* m_device = nullptr;
        RhiPipelineLayoutHandle m_computeLayout{};
        RhiPipelineLayoutHandle m_computeLayoutBindable{};
        RhiPipelineHandle m_marchPipeline{};
        RhiPipelineHandle m_resolvePipeline{};
        RhiPipelineLayoutHandle m_compositeLayout{};
        RhiPipelineLayoutHandle m_compositeLayoutBindable{};
        RhiPipelineHandle m_compositePipeline{};
        RhiPipelineHandle m_compositePipelineBindable{};

        RhiBufferHandle m_current{};       // uint2 per pixel (RGBA half)
        RhiBufferHandle m_currentDepth{};  // float per pixel, metres along the ray (< 0 = nothing hit)
        RhiBufferHandle m_history[2]{};    // uint2 per pixel (RGBA half)
        bool m_historyReadable[2] = { false, false };  // in ShaderResource (else UnorderedAccess)
        RhiBufferHandle m_constantRing[RING_SIZE]{};   // CpuToGpu, 256 B
        uint32_t m_constantSlot = 0;
        uint32_t m_write = 0;              // history index the next resolve writes
        uint32_t m_width = 0;
        uint32_t m_height = 0;

        bool m_historyValid = false;
        float m_prevViewProj[16] = {};
        float m_prevCamPos[3] = { 0.0f, 0.0f, 0.0f };
    };
}

namespace SasamiEngine { using namespace Renderer; }
