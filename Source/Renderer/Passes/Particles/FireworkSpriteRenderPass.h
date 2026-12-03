#pragma once

#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"
#include "Renderer/Scene/DynamicVertexRing.h"
#include "Renderer/Structures/Vertex.h"

#include <cstddef>
#include <cstdint>

namespace SasamiEngine::Renderer
{
    // Firework stars (FireworkSystem) as camera-facing emissive sprites, added into the HDR SceneColor
    // (additive blending, the usual choice for self-lit particles: order-independent, no sorting), depth-tested
    // against the scene and never written. A star is stretched along its velocity into a short streak.
    // The owner writes 4 vertices per star, FireworkSystem::BuildSpriteVertices; only the first liveStars quads
    // are drawn. Vertices go through a plain CpuToGpu DynamicVertexRing (no staging copy), so the frame needs no
    // extra copy hook. Inserted after "Particles", else "Skybox", else "Lighting". Run on DX12 only so far.
    class FireworkSpriteRenderPass : public IRenderPass
    {
    public:
        std::string_view Tag()      const override { return "FireworkSprites"; }
        std::string_view PhaseTag() const override { return "Scene"; }
        void BuildRequirements(RenderPassRequirementBuilder& builder) const override;
        void Setup(RenderGraphBuilder& builder) const override;
        bool Execute(const RenderPassContextView& context) const override;

        bool Initialize(IRHIDevice& device);
        // (Re)creates buffers for `starCapacity` quads. The GPU must be idle.
        bool SetCapacity(IRHIDevice& device, uint32_t starCapacity);
        // Writes the first liveStars * 4 vertices of `vertices` (capacity * 4 entries) and draws only those.
        bool Update(IRHIDevice& device, const Vertex* vertices, size_t vertexCount, uint32_t liveStars, uint64_t frame);
        void Release(IRHIDevice& device);
        bool HasCapacity() const { return m_capacity != 0; }
        uint32_t Capacity() const { return m_capacity; }
        uint32_t LiveStars() const { return m_liveStars; }

    private:
        static constexpr uint32_t kVertexSlots = 4;

        bool CreatePipeline(IRHIDevice& device);

        RhiPipelineLayoutHandle m_pipelineLayout{};
        RhiPipelineHandle       m_pipeline{};
        RhiPipelineLayoutHandle m_pipelineLayoutBindable{};
        RhiPipelineHandle       m_pipelineBindable{};

        DynamicVertexRing     m_ring;
        RhiBufferHandle       m_indexBuffer{};
        RhiIndexBufferBinding m_indexBinding{};
        uint32_t m_capacity = 0;
        uint32_t m_liveStars = 0;
        bool m_initialized = false;
    };
}

namespace SasamiEngine { using namespace Renderer; }
