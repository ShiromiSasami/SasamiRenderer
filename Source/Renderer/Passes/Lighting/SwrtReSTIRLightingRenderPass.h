#pragma once

#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"

namespace SasamiEngine::Renderer
{
    // Runs the SWRT ReSTIR DI pass (SWRTExecutor::ExecuteReSTIRLighting: SWRT_Shadow_ReSTIR_CS) inside
    // the Scene phase right before "Lighting", after the GBuffer it reads. Per pixel it picks one
    // point / spot light by RIS and traces its shadow ray; DeferredLighting_PS (t23) shades that light
    // with weight W * visibility in place of its own point / spot loops. Does nothing while the
    // renderer leaves the service empty (setting off or SWRT not ready). DX12 only.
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

// Same reason as the Foundation headers: the directive sits on
// SasamiEngine so that anything nested under it finds these names by enclosing-namespace lookup.
namespace SasamiEngine { using namespace Renderer; }
