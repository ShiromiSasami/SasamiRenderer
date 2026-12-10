#pragma once

#include "Renderer/Settings/SwrtAoDenoiseSettings.h"
#include "Renderer/RHI/GraphicsDevice.h"

#include <cstdint>

namespace SasamiEngine::inline Renderer
{
    // Denoises the SWRT AO texture in place after SWRT_AO_CS has written it (SWRT_AO_Temporal_CS +
    // SWRT_AO_Blur_CS). Keeps its own ping-pong history (R16G16F: ao, history length), a copy of the
    // previous GBuffer normal/distance for reprojection, blur scratch, a small shader-visible heap
    // and an upload ring for the temporal constants. DX12-only, like the rest of SWRT.
    class SwrtAoDenoiser
    {
    public:
        struct FrameInputs
        {
            uint32_t width = 0;
            uint32_t height = 0;
            float invViewProjection[16] = {};
            float cameraPosition[3] = {};
            ID3D12Resource* aoTexture = nullptr;       // RGBA8, UNORDERED_ACCESS on entry and exit
            ID3D12Resource* gbufferNormal = nullptr;   // RGBA16F, NON_PIXEL_SHADER_RESOURCE
        };

        bool Denoise(IRHIDevice& device, CommandList& cmdList, const FrameInputs& in, const SwrtAoDenoiseSettings& settings);

        // Drops the history (the next Denoise starts from the raw AO).
        void ResetHistory() { m_historyValid = false; }

    private:
        bool EnsurePipelines(IRHIDevice& device);
        bool EnsureTargets(IRHIDevice& device, uint32_t width, uint32_t height);

        static constexpr uint32_t kRingSlots = 4u;            // assumes < 4 frames in flight
        static constexpr uint32_t kDescriptorsPerDispatch = 6u; // t0-t3, u0-u1
        static constexpr uint32_t kDispatchesPerFrame = 4u;   // temporal + up to 3 blur

        bool m_pipelinesFailed = false;
        // Borrowed from the device (CreateRhiPipelineLayout / CreateRhiComputePipeline own them).
        ID3D12RootSignature* m_rootSignature = nullptr;
        ID3D12PipelineState* m_temporalPso = nullptr;
        ID3D12PipelineState* m_blurPso = nullptr;
        DescriptorHeap m_heap;
        UINT m_increment = 0;
        Resource m_constants;
        uint8_t* m_constantsMapped = nullptr;

        Resource m_history[2];
        Resource m_surface[2];
        Resource m_scratch[2];
        uint32_t m_width = 0;
        uint32_t m_height = 0;
        uint32_t m_writeIndex = 0;
        uint32_t m_ringIndex = 0;
        bool m_historyValid = false;
        float m_prevViewProjection[16] = {};
        float m_prevCameraPosition[3] = {};
    };
}
