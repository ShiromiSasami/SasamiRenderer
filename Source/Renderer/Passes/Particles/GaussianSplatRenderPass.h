#pragma once

#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"

#include <cstdint>
#include <vector>

namespace SasamiEngine::Renderer
{
    struct GaussianSplatData;

    // 3D Gaussian Splatting (GaussianSplatCloud) drawn as EWA screen-space ellipses (Zwicker et al. 2001,
    // Kerbl et al. 2023 eq. 5): GaussianSplat_VS projects each 3D covariance to a 2D one, evaluates the SH colour
    // and spans a 3-sigma quad along its eigenvectors; GaussianSplat_PS writes exp(-d^2 / 2) * opacity, alpha
    // blended back to front into the HDR SceneColor, depth-tested against the scene and never written.
    // The order is a CPU radix sort (PrepareFrame, only when the camera moved), uploaded to a CpuToGpu ring.
    // Inserted after "Particles", else "Skybox", else "Lighting". DX12 only: the buffers are bound as inline
    // root SRVs through GetRhiBufferGpuAddress, which the other backends do not implement (debt).
    class GaussianSplatRenderPass : public IRenderPass
    {
    public:
        struct Stats
        {
            uint32_t count = 0;
            uint32_t shDegree = 0;
            double uploadMs = 0.0;
            double lastSortMs = 0.0;
            uint64_t sorts = 0;
        };

        std::string_view Tag()      const override { return "GaussianSplats"; }
        std::string_view PhaseTag() const override { return "Scene"; }
        void BuildRequirements(RenderPassRequirementBuilder& builder) const override;
        void Setup(RenderGraphBuilder& builder) const override;
        bool Execute(const RenderPassContextView& context) const override;

        bool Initialize(IRHIDevice& device);
        // Uploads `data` (replacing the previous cloud). The GPU must be idle. Fails on non-DX12 backends.
        bool SetSplats(IRHIDevice& device, const GaussianSplatData& data, std::string& error);
        // Sorts back to front for `viewProj` when it changed since the last sort and writes the frame's order slot.
        void PrepareFrame(IRHIDevice& device, const float viewProj[16], uint64_t frame);
        void Release(IRHIDevice& device);
        bool HasSplats() const { return m_stats.count != 0; }
        const Stats& GetStats() const { return m_stats; }

    private:
        static constexpr uint32_t kOrderSlots = 4;

        bool CreatePipeline(IRHIDevice& device);

        RhiPipelineLayoutHandle m_pipelineLayout{};
        RhiPipelineHandle       m_pipeline{};
        RhiPipelineLayoutHandle m_pipelineLayoutBindable{};
        RhiPipelineHandle       m_pipelineBindable{};

        RhiBufferHandle m_splatBuffer{};
        RhiBufferHandle m_shBuffer{};
        RhiBufferHandle m_orderBuffers[kOrderSlots]{};
        RhiGpuAddress m_splatGpu = 0;
        RhiGpuAddress m_shGpu = 0;
        RhiGpuAddress m_orderGpu[kOrderSlots]{};
        uint32_t m_orderSlot = 0;
        uint64_t m_orderFrame = UINT64_MAX;
        bool m_orderValid = false;

        std::vector<float> m_positions;     // kept for the CPU sort
        std::vector<uint32_t> m_order;
        std::vector<uint32_t> m_sortScratch;
        float m_sortedViewProj[16] = {};
        uint32_t m_shStrideUints = 0;
        Stats m_stats;
        bool m_initialized = false;
    };
}

namespace SasamiEngine { using namespace Renderer; }
