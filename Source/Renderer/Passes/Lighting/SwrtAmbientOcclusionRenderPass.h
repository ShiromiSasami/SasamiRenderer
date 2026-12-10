#pragma once

#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"

namespace SasamiEngine::inline Renderer
{
    // Runs the SWRT ambient occlusion (SWRTExecutor::ExecuteAmbientOcclusion: SWRT_AO_CS + the
    // SwrtAoDenoiser) inside the Scene phase right before "Lighting", after the GBuffer it reads.
    // It used to be a completion node of the Scene phase, which runs after every Scene pass, so
    // DeferredLighting shaded each frame with the previous frame's AO and the AO trailed the
    // geometry while the camera moved. Does nothing while the renderer leaves the service empty
    // (RTAO off or not ready).
    class SwrtAmbientOcclusionRenderPass : public IRenderPass
    {
    public:
        std::string_view Tag() const override { return "SwrtAmbientOcclusion"; }
        std::string_view PhaseTag() const override { return "Scene"; }
        void BuildRequirements(RenderPassRequirementBuilder& builder) const override;
        void Setup(RenderGraphBuilder& builder) const override;
        bool Execute(const RenderPassContextView& context) const override;
    };
}
