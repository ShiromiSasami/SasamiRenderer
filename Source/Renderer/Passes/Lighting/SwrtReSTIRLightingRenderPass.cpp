#include "Renderer/Passes/Lighting/SwrtReSTIRLightingRenderPass.h"

import Sasami.Common;
#include "Renderer/RenderGraph/RenderGraph.h"

namespace SasamiEngine::inline Renderer
{
    void SwrtReSTIRLightingRenderPass::BuildRequirements(RenderPassRequirementBuilder& builder) const
    {
        (void)builder;
    }

    void SwrtReSTIRLightingRenderPass::Setup(RenderGraphBuilder& builder) const
    {
        // The graph leaves GBufferNormal in PIXEL_SHADER_RESOURCE; ExecuteReSTIRLighting moves it to
        // NON_PIXEL_SHADER_RESOURCE for its compute pass and back.
        builder.Read("GBufferNormal");
        builder.DependsOnPrevious();
    }

    bool SwrtReSTIRLightingRenderPass::Execute(const RenderPassContextView& context) const
    {
        if (!context.IsSatisfied()) {
            DebugLog("SwrtReSTIRLightingRenderPass::Execute: runtime context is invalid.\n");
            return false;
        }
        const auto& executeDi = context.Services().executeSoftwareReSTIRLighting;
        const auto& executeGi = context.Services().executeSoftwareReSTIRGI;
        // DI and GI own separate outputs: a DI failure must not skip GI.
        const bool diOk = executeDi ? executeDi() : true;
        const bool giOk = executeGi ? executeGi() : true;
        return diOk && giOk;
    }
}
