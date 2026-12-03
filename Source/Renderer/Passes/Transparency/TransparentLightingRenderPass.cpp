#include "Renderer/Passes/Transparency/TransparentLightingRenderPass.h"
#include "Renderer/RenderGraph/RenderGraph.h"
#include "Common/Tools/DebugOutput.h"

namespace SasamiEngine::Renderer
{
    void TransparentLightingRenderPass::BuildRequirements(RenderPassRequirementBuilder& builder) const
    {
        builder.RequireRhiGraphicsBase();
        builder.RequireSrvHeap();
        builder.RequireDrawTransparentItems();
    }

    void TransparentLightingRenderPass::Setup(RenderGraphBuilder& builder) const
    {
        builder.Read("ShadowMap");
        builder.Read("SceneDepth");
        builder.Read("TransparentBackfaceDistance");
        builder.Write("TransparentOitAccum");
        builder.Write("TransparentOitRevealage");
        builder.UseColorTarget("TransparentOitAccum");
        builder.UseColorTarget("TransparentOitRevealage");
        // Depth-tested without writes (both OIT PSOs use DepthWriteMask ZERO) while the
        // shader samples SceneDepth, so bind the read-only DSV.
        builder.UseReadOnlyDepthTarget("SceneDepth");
        builder.DependsOnPrevious();
    }

    bool TransparentLightingRenderPass::Execute(const RenderPassContextView& context) const
    {
        if (!context.IsSatisfied()) {
            DebugLog("TransparentLightingRenderPass::Execute: runtime context is invalid.\n");
            return false;
        }
        const RenderPassFrameInputs& inputs = context.Inputs();
        const RenderPassExecutionServices& services = context.Services();

        Execute(inputs.execution.commandEncoder,
                *inputs.execution.pipelineStateCache,
                *inputs.execution.srvHeap,
                *inputs.execution.viewport,
                *inputs.execution.scissorRect,
                inputs.shadow.shadowSrv,
                inputs.shadow.spotShadowSrv,
                inputs.shadow.pointShadowSrv,
                inputs.shadow.vsmSrv,
                inputs.lighting.lightSrvTable,
                inputs.lighting.iblSrvTable,
                inputs.transmissionSceneColorSrv,
                inputs.gbuffer.depthSrv,
                inputs.transparentBackfaceDistanceSrv,
                inputs.lighting.lightCbGpu,
                services.drawTransparentItems,
                services.drawSkinnedTransparentItems);
        return true;
    }

    void TransparentLightingRenderPass::Execute(IRhiCommandEncoder* enc,
                                                RenderPipelineStateCache& pipelineStateCache,
                                                DescriptorHeap& srvHeap,
                                                const Viewport& viewport,
                                                const Rect& scissorRect,
                                                GpuDescriptorHandle shadowSrv,
                                                GpuDescriptorHandle spotShadowSrv,
                                                GpuDescriptorHandle pointShadowSrv,
                                                GpuDescriptorHandle vsmSrv,
                                                GpuDescriptorHandle lightSrvTable,
                                                GpuDescriptorHandle iblSrvTable,
                                                GpuDescriptorHandle transmissionSceneColorSrv,
                                                GpuDescriptorHandle sceneDepthSrv,
                                                GpuDescriptorHandle transparentBackfaceDistanceSrv,
                                                D3D12_GPU_VIRTUAL_ADDRESS lightCbGpu,
                                                const std::function<void()>& drawCallback,
                                                const std::function<void()>& drawSkinnedCallback) const
    {
        if (!enc) {
            return;
        }

        enc->SetGraphicsPipelineLayout(pipelineStateCache.GetRootLayout());
        enc->SetViewports(reinterpret_cast<const RhiViewport*>(&viewport), 1);
        enc->SetScissors(reinterpret_cast<const RhiRect*>(&scissorRect), 1);

        // Tessellation is the opaque pass's responsibility; the OIT transparent pass has no such path.
        enc->SetGraphicsPipeline(RenderPipelineStateCache::MakePipelineHandle(pipelineStateCache.GetTransparentOitPipelineState()));
        enc->SetPrimitiveTopology(RhiPrimitiveTopology::TriangleList);

        enc->SetDescriptorHeap(RenderPipelineStateCache::MakeDescriptorHeapHandle(srvHeap));
        enc->SetGraphicsDescriptorTable(1,  { shadowSrv.ptr });
        enc->SetGraphicsDescriptorTable(4,  { lightSrvTable.ptr });
        enc->SetGraphicsDescriptorTable(5,  { iblSrvTable.ptr });
        // Root parameter 6 (material occlusion texture, t7) is overwritten per draw item by the draw loop; binding it here is always discarded.
        enc->SetGraphicsDescriptorTable(7,  { transmissionSceneColorSrv.ptr });
        enc->SetGraphicsDescriptorTable(11, { sceneDepthSrv.ptr });
        enc->SetGraphicsDescriptorTable(12, { spotShadowSrv.ptr });
        enc->SetGraphicsDescriptorTable(13, { vsmSrv.ptr });
        enc->SetGraphicsDescriptorTable(15, { pointShadowSrv.ptr });
        enc->SetGraphicsDescriptorTable(14, { transparentBackfaceDistanceSrv.ptr });

        if (lightCbGpu != 0) {
            enc->SetGraphicsConstantBufferView(3, lightCbGpu);
        }

        if (drawCallback) {
            drawCallback();
        }

        if (drawSkinnedCallback) {
            enc->SetGraphicsPipelineLayout(pipelineStateCache.GetSkinnedRootLayout());
            enc->SetGraphicsPipeline(RenderPipelineStateCache::MakePipelineHandle(pipelineStateCache.GetSkinnedTransparentOitPipelineState()));
            enc->SetPrimitiveTopology(RhiPrimitiveTopology::TriangleList);
            enc->SetGraphicsDescriptorTable(1,  { shadowSrv.ptr });
            enc->SetGraphicsDescriptorTable(4,  { lightSrvTable.ptr });
            enc->SetGraphicsDescriptorTable(5,  { iblSrvTable.ptr });
            enc->SetGraphicsDescriptorTable(7,  { transmissionSceneColorSrv.ptr });
            enc->SetGraphicsDescriptorTable(11, { sceneDepthSrv.ptr });
            enc->SetGraphicsDescriptorTable(12, { spotShadowSrv.ptr });
            enc->SetGraphicsDescriptorTable(13, { vsmSrv.ptr });
            enc->SetGraphicsDescriptorTable(15, { pointShadowSrv.ptr });
            enc->SetGraphicsDescriptorTable(14, { transparentBackfaceDistanceSrv.ptr });
            if (lightCbGpu != 0) {
                enc->SetGraphicsConstantBufferView(3, lightCbGpu);
            }
            drawSkinnedCallback();
        }
    }
}
