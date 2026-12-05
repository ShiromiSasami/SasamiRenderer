#include "Renderer/Passes/Geometry/GBufferRenderPass.h"

import Sasami.Common;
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

        // render.tessellation 2 draws the same opaque items on AS/MS; HS/DS when that path is unavailable.
        const bool drawnOnMeshShader = policy.useTessellation && services.drawTessellationMeshlets &&
                                       services.drawTessellationMeshlets();
        if (!drawnOnMeshShader) {
            Execute(inputs.execution.commandEncoder,
                    *inputs.execution.pipelineStateCache,
                    *inputs.execution.srvHeap,
                    *inputs.execution.viewport,
                    *inputs.execution.scissorRect,
                    inputs.lighting.lightCbGpu,
                    policy.useTessellation,
                    policy.useTessellationWireframe,
                    policy.useTessellationDebugColors,
                    services.drawOpaqueItems);
        }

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
                                          RhiGpuAddress lightCbGpu,
                                          bool useTessellation,
                                          bool useTessellationWireframe,
                                          bool useTessellationDebugColors,
                                          const std::function<void()>& drawCallback) const
    {
        if (!enc) {
            return;
        }

        enc->SetGraphicsPipelineLayout(pipelineStateCache.GetGBufferLayout());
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

        // G-Buffer fill only needs LightCB (mip bias) and the material bindings the draw callback sets
        // (GBUFFER_MATERIAL_SLOTS); lighting inputs belong to the deferred Lighting pass. LightCB used
        // to arrive as a leftover of the shadow pass's main-layout binding; the own layout clears that.
        enc->SetDescriptorHeap(RenderPipelineStateCache::MakeDescriptorHeapHandle(srvHeap));
        if (lightCbGpu != 0) {
            enc->SetGraphicsConstantBufferView(GBUFFER_MATERIAL_SLOTS.lightCb, lightCbGpu);
        }

        if (drawCallback) {
            drawCallback();
        }
    }
}
