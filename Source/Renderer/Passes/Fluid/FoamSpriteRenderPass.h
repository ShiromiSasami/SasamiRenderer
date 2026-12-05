#pragma once

#include "Renderer/Graphics/WaterAndAtmosphereSettings.h"

#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"
#include "Renderer/Scene/DynamicVertexRing.h"
#include "Renderer/Structures/Vertex.h"

#include <cstddef>
#include <cstdint>

namespace SasamiEngine::Renderer
{
    // Foam composite after Akinci et al. 2013 (stage 4b-2b-2): FoamThicknessRenderPass sums the foam grains'
    // coverage T per pixel; FoamSprites then gives the foam layer the opacity C(T) = (s(T) - s(0)) / (1 - s(0)),
    // s(T) = 1 / (1 + exp(-k (T - t0))), shared among the grains by their own coverage (alpha_i = C(T) c_i / T).
    // The paper maps thickness through a sigmoid; the normalisation (C(0) = 0, C(inf) = 1), the per-grain share
    // and k, t0 are ours (by eye).
    using Renderer::Graphics::FoamThicknessSettings;

    // Whitewater grains (spray / foam / bubbles) drawn as camera-facing soft sprites, after the scaled-down
    // screen-space foam of Akinci, Dippel, Akinci & Teschner 2013 ("Screen Space Foam Rendering", WSCG 21(3)):
    // per-kind radial falloff f(x, b, n, m) = (1 - (x/b)^n)^m (spray n = 1.5, foam n = 2.25, bubbles the
    // hollow ring 1 - f(x, 1, 2, 1)), a sphere normal across the sprite for sun/sky lighting, and a clump
    // darkening that stands in for the paper's multi-radius foam SSAO. Deviation: one alpha-blended pass, no
    // thickness target and no sigmoid; the clump darkening comes from a per-grain neighbour density the owner
    // computes on the CPU. Grains under the opaque ocean fail the depth test. Optional thickness composite: see
    // FoamThicknessSettings.
    // The owner writes 4 vertices per grain (one quad) with Vertex used as:
    //   position = grain centre, normal = (shutter motion x, y, radius), color = (kind 0/1/2, opacity, density 0..1, packed rock normal or motion z),
    //   uv = (seed, age), see FoamSprite_VS. Vertices go through a DynamicVertexRing; only the first liveGrains quads are drawn.
    // Inserted after "OceanSurface" (or "FluidSurface") once a capacity is set. DX12-only debt like OceanSurface.
    class FoamSpriteRenderPass : public IRenderPass
    {
    public:
        std::string_view Tag()      const override { return "FoamSprites"; }
        std::string_view PhaseTag() const override { return "Scene"; }
        void BuildRequirements(RenderPassRequirementBuilder& builder) const override;
        void Setup(RenderGraphBuilder& builder) const override;
        bool Execute(const RenderPassContextView& context) const override;

        bool Initialize(IRHIDevice& device);
        // (Re)creates buffers for `grainCapacity` quads. The GPU must be idle.
        bool SetCapacity(IRHIDevice& device, uint32_t grainCapacity);
        // Writes the first liveGrains * 4 vertices of `vertices` (capacity * 4 entries) and draws only those.
        bool Update(IRHIDevice& device, const Vertex* vertices, size_t vertexCount, uint32_t liveGrains, uint64_t frame);
        // Copies what Update wrote into the ring's GpuOnly copy (DynamicVertexRing::RecordCopies). Once per
        // frame, before the grains are drawn.
        void RecordVertexCopies(IRhiCommandEncoder& encoder) { m_ring.RecordCopies(encoder); }
        void Release(IRHIDevice& device);
        bool HasCapacity() const { return m_capacity != 0; }
        bool IsInitialized() const { return m_initialized; }
        uint32_t LiveGrains() const { return m_liveGrains; }

        void SetThicknessSettings(const FoamThicknessSettings& settings) { m_thickness = settings; }
        const FoamThicknessSettings& GetThicknessSettings() const { return m_thickness; }
        // Draws the grains' foam coverage into the bound R16F target (FoamThicknessRenderPass).
        bool RecordThickness(const RenderPassFrameInputs& inputs) const;

    private:
        static constexpr uint32_t kVertexSlots = 4;

        bool CreatePipeline(IRHIDevice& device);
        bool RecordGrains(const RenderPassFrameInputs& inputs, RhiPipelineHandle pipeline, bool bindThickness) const;

        RhiPipelineLayoutHandle m_pipelineLayout{};
        RhiPipelineHandle       m_pipeline{};
        RhiPipelineHandle       m_thicknessPipeline{};
        RhiPipelineLayoutHandle m_pipelineLayoutBindable{};
        RhiPipelineHandle       m_pipelineBindable{};
        RhiPipelineHandle       m_thicknessPipelineBindable{};
        FoamThicknessSettings   m_thickness;

        DynamicVertexRing     m_ring;
        RhiBufferHandle       m_indexBuffer{};
        RhiIndexBufferBinding m_indexBinding{};
        uint32_t m_capacity = 0;
        uint32_t m_liveGrains = 0;
        bool m_initialized = false;
    };
}

// Same reason as the Foundation headers: the directive sits on
// SasamiEngine so that anything nested under it finds these names by enclosing-namespace lookup.
namespace SasamiEngine { using namespace Renderer; }
