#pragma once

#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"

namespace SasamiEngine::Renderer
{
    // SSAO temporal accumulation (SsaoStabilitySettings::temporal, SSAO_Temporal_PS.hlsl): blends the
    // blurred SSAO of this frame into last frame's reprojected result. Reads "SSAOBlur", "SceneDepth" and
    // "SSAOTemporalHistory", writes "SSAOTemporal" (the Renderer swaps the two physical targets every frame).
    // Inserted after "SSAOBlur" while enabled. DX12 only, like the SSAO passes it follows.
    class SSAOTemporalRenderPass : public IRenderPass
    {
    public:
        std::string_view Tag() const override { return "SSAOTemporal"; }
        std::string_view PhaseTag() const override { return "Scene"; }
        void BuildRequirements(RenderPassRequirementBuilder& builder) const override;
        void Setup(RenderGraphBuilder& builder) const override;
        bool Execute(const RenderPassContextView& context) const override;

        // Set by the Renderer each frame before the graph is built: false while temporal is off or its targets
        // were not imported, so Setup declares nothing (an undeclared import would fail the whole graph).
        void SetActive(bool active) { m_active = active; }

    private:
        bool m_active = false;
    };
}

// Same reason as the Foundation headers: the directive sits on
// SasamiEngine so that anything nested under it finds these names by enclosing-namespace lookup.
namespace SasamiEngine { using namespace Renderer; }
