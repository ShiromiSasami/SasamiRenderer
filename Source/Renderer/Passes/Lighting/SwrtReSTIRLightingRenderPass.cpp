#include "Renderer/Passes/Lighting/SwrtReSTIRLightingRenderPass.h"

#include "Common/Tools/DebugOutput.h"
#include "Renderer/RenderGraph/RenderGraph.h"

namespace SasamiEngine::Renderer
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
        const auto& execute = context.Services().executeSoftwareReSTIRLighting;
        return execute ? execute() : true;
    }
}
