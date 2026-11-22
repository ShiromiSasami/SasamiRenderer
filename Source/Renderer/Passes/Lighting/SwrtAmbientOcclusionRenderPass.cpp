#include "Renderer/Passes/Lighting/SwrtAmbientOcclusionRenderPass.h"

#include "Foundation/Tools/DebugOutput.h"
#include "Renderer/RenderGraph/RenderGraph.h"

namespace SasamiEngine::Render
{
    void SwrtAmbientOcclusionRenderPass::BuildRequirements(RenderPassRequirementBuilder& builder) const
    {
        (void)builder;
    }

    void SwrtAmbientOcclusionRenderPass::Setup(RenderGraphBuilder& builder) const
    {
        // The graph leaves these in PIXEL_SHADER_RESOURCE; ExecuteAmbientOcclusion moves them to
        // NON_PIXEL_SHADER_RESOURCE for its compute passes and back.
        builder.Read("GBufferAlbedo");
        builder.Read("GBufferNormal");
        builder.Read("GBufferMaterial");
        builder.DependsOnPrevious();
    }

    bool SwrtAmbientOcclusionRenderPass::Execute(const RenderPassContextView& context) const
    {
        if (!context.IsSatisfied()) {
            DebugLog("SwrtAmbientOcclusionRenderPass::Execute: runtime context is invalid.\n");
            return false;
        }
        const auto& execute = context.Services().executeSoftwareAmbientOcclusion;
        return execute ? execute() : true;
    }
}
