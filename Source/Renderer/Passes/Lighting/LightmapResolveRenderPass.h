#pragma once

#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"

#include <cstdint>
#include <string>

namespace SasamiEngine::inline Renderer
{
    namespace Lightmap { struct LightmapScene; }

    // Lightmap L2: draws the lightmapped meshes of the latest LightmapScene with their UV2 and writes
    // the baked sun texels of each visible pixel into "LightmapScreen" (RGBA8, cleared to 0; see
    // LightmapResolve_PS.hlsl). DeferredLighting_PS reads it at t28 while `lightmap mode vis|irr`
    // sets LightCB u_lightCounts.w bit 128 / 256. Inserted before "Lighting", after every GBuffer
    // writer. DX12 only (debt): the native DX11 / Vulkan / GL frames have no lightmap.
    class LightmapResolveRenderPass : public IRenderPass
    {
    public:
        std::string_view Tag() const override { return "LightmapResolve"; }
        std::string_view PhaseTag() const override { return "Scene"; }
        void BuildRequirements(RenderPassRequirementBuilder& builder) const override;
        void Setup(RenderGraphBuilder& builder) const override;
        bool Execute(const RenderPassContextView& context) const override;

        // Builds the vertex / index buffers (world positions + UV2) and the texel buffer of `scene`
        // (needs a finished build with a valid sun bake). Waits for the GPU before replacing the
        // previous buffers; on failure the previous upload stays. Creates the pipeline on first use.
        bool Upload(IRHIDevice& device, const Lightmap::LightmapScene& scene, std::string& outError);
        bool HasData() const { return m_indexCount > 0; }
        // Frees the uploaded buffers (the caller has waited for the GPU).
        void Release(IRHIDevice& device) { ReleaseBuffers(device); }

        // Set by the Renderer each frame before the graph is built: false while the mode is off,
        // nothing is uploaded or the target was not imported, so Setup declares nothing.
        void SetActive(bool active) { m_active = active; }

    private:
        bool CreatePipeline(IRHIDevice& device, std::string& outError);
        void ReleaseBuffers(IRHIDevice& device);

        RhiPipelineLayoutHandle m_pipelineLayout{};
        RhiPipelineHandle       m_pipeline{};
        RhiPipelineLayoutHandle m_pipelineLayoutBindable{};
        RhiPipelineHandle       m_pipelineBindable{};

        RhiBufferHandle m_vertexBuffer{};
        RhiBufferHandle m_indexBuffer{};
        RhiBufferHandle m_texelBuffer{};
        RhiVertexBufferBinding m_vertexBinding{};
        RhiIndexBufferBinding  m_indexBinding{};
        RhiGpuAddress m_texelBufferGpu = 0;
        uint32_t m_indexCount = 0;
        uint32_t m_pageWidth = 0;
        uint32_t m_pageHeight = 0;
        bool m_active = false;
    };
}
