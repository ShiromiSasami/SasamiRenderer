#include "Renderer/Passes/Fluid/UnderwaterBackdropCopyRenderPass.h"

#include "Foundation/Tools/DebugOutput.h"
#include "Renderer/RenderGraph/RenderGraph.h"

namespace SasamiEngine::Render
{
    void UnderwaterBackdropCopyRenderPass::BuildRequirements(RenderPassRequirementBuilder& builder) const
    {
    }

    void UnderwaterBackdropCopyRenderPass::Setup(RenderGraphBuilder& builder) const
    {
        builder.ReadAsCopySource("SceneColor");
        builder.WriteAsCopyDest("TransmissionSceneColor");
        builder.DependsOnPrevious();
    }

    bool UnderwaterBackdropCopyRenderPass::Execute(const RenderPassContextView& context) const
    {
        if (!context.IsSatisfied()) {
            DebugLog("UnderwaterBackdropCopyRenderPass::Execute: runtime context is invalid.\n");
            return false;
        }
        // Above the water the underwater pass draws nothing, so the copy is not needed either.
        if (!context.Inputs().lighting.cameraUnderwater) {
            return true;
        }
        const RenderPassExecutionServices& services = context.Services();
        if (services.copySceneColorForTransmission && !services.copySceneColorForTransmission()) {
            DebugLog("UnderwaterBackdropCopyRenderPass::Execute: scene color copy failed.\n");
            return false;
        }
        return true;
    }
}
