#include "Renderer/Passes/Geometry/GBufferRenderPass.h"

#include "Common/Tools/DebugOutput.h"
#include "Renderer/Passes/Geometry/SkinnedOpaqueDrawUtility.h"
#include "Renderer/RenderGraph/RenderGraph.h"

namespace SasamiEngine::Renderer
{
    void GBufferRenderPass::BuildRequirements(RenderPassRequirementBuilder& builder) const
    {
        builder.RequireRhiGraphicsBase();
        builder.RequireSrvHeap();
        builder.RequireDrawOpaqueItems();
    }

    void GBufferRenderPass::Setup(RenderGraphBuilder& builder) const
    {
        builder.Write("SceneDepth");
        builder.Write("GBufferAlbedo");
        builder.Write("GBufferNormal");
        builder.Write("GBufferMaterial");
        builder.Write("GBufferEmissive");
        builder.Write("GBufferSpecularWorkflow");
        builder.UseColorTarget("GBufferAlbedo");
        builder.UseColorTarget("GBufferNormal");
        builder.UseColorTarget("GBufferMaterial");
        builder.UseColorTarget("GBufferEmissive");
        builder.UseColorTarget("GBufferSpecularWorkflow");
        builder.UseDepthTarget("SceneDepth");
        builder.DependsOnPrevious();
    }

    bool GBufferRenderPass::Execute(const RenderPassContextView& context) const
    {
        if (!context.IsSatisfied()) {
            DebugLog("GBufferRenderPass::Execute: runtime context is invalid.\n");
            return false;
        }

        const RenderPassExecutionPolicy& policy = context.Policy();

        const RenderPassFrameInputs& inputs = context.Inputs();
        const RenderPassExecutionServices& services = context.Services();

        Execute(inputs.execution.commandEncoder,
                *inputs.execution.pipelineStateCache,
                *inputs.execution.srvHeap,
                *inputs.execution.viewport,
                *inputs.execution.scissorRect,
                policy.useTessellation,
                policy.useTessellationWireframe,
                policy.useTessellationDebugColors,
                services.drawOpaqueItems);

        if (services.drawSkinnedOpaqueItems) {
            SkinnedOpaqueDrawUtility::ExecuteSkinnedOpaqueDraw(inputs.execution.commandEncoder,
                                            *inputs.execution.pipelineStateCache,
                                            inputs.execution.pipelineStateCache->GetSkinnedGBufferPipelineState(),
                                            *inputs.execution.srvHeap,
                                            services.drawSkinnedOpaqueItems);
        }
        return true;
    }

    void GBufferRenderPass::Execute(IRhiCommandEncoder* enc,
                                          RenderPipelineStateCache& pipelineStateCache,
                                          DescriptorHeap& srvHeap,
                                          const Viewport& viewport,
                                          const Rect& scissorRect,
                                          bool useTessellation,
                                          bool useTessellationWireframe,
                                          bool useTessellationDebugColors,
                                          const std::function<void()>& drawCallback) const
    {
        if (!enc) {
            return;
        }

        enc->SetGraphicsPipelineLayout(pipelineStateCache.GetRootLayout());
        enc->SetViewports(reinterpret_cast<const RhiViewport*>(&viewport), 1);
        enc->SetScissors(reinterpret_cast<const RhiRect*>(&scissorRect), 1);

        // Wireframe wins over the patch colours. The patch colours use
        // the GBuffer-output debug PSO (Tessellation_Debug_GBuffer_PS), lit by the Lighting pass.
        if (useTessellation && useTessellationWireframe) {
            enc->SetGraphicsPipeline(RenderPipelineStateCache::MakePipelineHandle(pipelineStateCache.GetTessellationGBufferWireframePipelineState()));
            enc->SetPrimitiveTopology(RhiPrimitiveTopology::PatchList);
        } else if (useTessellation && useTessellationDebugColors) {
            enc->SetGraphicsPipeline(RenderPipelineStateCache::MakePipelineHandle(pipelineStateCache.GetTessellationGBufferDebugPipelineState()));
            enc->SetPrimitiveTopology(RhiPrimitiveTopology::PatchList);
        } else if (useTessellation) {
            enc->SetGraphicsPipeline(RenderPipelineStateCache::MakePipelineHandle(pipelineStateCache.GetTessellationGBufferPipelineState()));
            enc->SetPrimitiveTopology(RhiPrimitiveTopology::PatchList);
        } else {
            enc->SetGraphicsPipeline(RenderPipelineStateCache::MakePipelineHandle(pipelineStateCache.GetGBufferPipelineState()));
            enc->SetPrimitiveTopology(RhiPrimitiveTopology::TriangleList);
        }

        // G-Buffer fill only needs the material bindings the draw callback sets;
        // lighting inputs belong to the deferred Lighting pass.
        enc->SetDescriptorHeap(RenderPipelineStateCache::MakeDescriptorHeapHandle(srvHeap));

        if (drawCallback) {
            drawCallback();
        }
    }
}
