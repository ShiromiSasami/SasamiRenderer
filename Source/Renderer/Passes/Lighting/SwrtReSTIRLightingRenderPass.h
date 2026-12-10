#pragma once

#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"

namespace SasamiEngine::inline Renderer
{
    // Runs the SWRT ReSTIR DI pass (SWRTExecutor::ExecuteReSTIRLighting: SWRT_Shadow_ReSTIR_CS) inside
    // the Scene phase right before "Lighting", after the GBuffer it reads. Per pixel it picks one
    // point / spot light by RIS and traces its shadow ray; DeferredLighting_PS (t23) shades that light
    // with weight W * visibility in place of its own point / spot loops. It also runs ReSTIR GI
    // (SWRTExecutor::ExecuteReSTIRGI: SWRT_ReSTIR_GI_CS), whose indirect diffuse DeferredLighting_PS
    // reads at t24. Each part does nothing while the renderer leaves its service empty (setting off or
    // SWRT not ready). DX12 only.
    class SwrtReSTIRLightingRenderPass : public IRenderPass
    {
    public:
        std::string_view Tag() const override { return "SwrtReSTIRLighting"; }
        std::string_view PhaseTag() const override { return "Scene"; }
        void BuildRequirements(RenderPassRequirementBuilder& builder) const override;
        void Setup(RenderGraphBuilder& builder) const override;
        bool Execute(const RenderPassContextView& context) const override;
    };
}
