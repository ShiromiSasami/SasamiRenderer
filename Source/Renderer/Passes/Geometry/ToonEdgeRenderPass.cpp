#include "Renderer/Passes/Geometry/ToonEdgeRenderPass.h"

#include "Foundation/Tools/DebugOutput.h"
#include "Renderer/RenderGraph/RenderGraph.h"
#include "Renderer/Resources/RenderPipelineStateCache.h"

namespace SasamiEngine::Render
{
    void ToonEdgeRenderPass::BuildRequirements(RenderPassRequirementBuilder& builder) const
    {
        builder.RequireGraphicsBase();
        builder.RequireFrameCoordinator();
        builder.RequireFrame();
    }

    void ToonEdgeRenderPass::Setup(RenderGraphBuilder& builder) const
    {
        if (!m_active) {
            builder.DependsOnPrevious();
            return;
        }
        builder.Read("SceneDepth");
        builder.Read("GBufferNormal");
        builder.Read("GBufferSpecularWorkflow");
        builder.Write("SceneColor");
        builder.UseColorTarget("SceneColor");
        builder.DependsOnPrevious();
    }

    bool ToonEdgeRenderPass::Execute(const RenderPassContextView& context) const
    {
        if (!m_active) {
            return true;
        }
        if (!context.IsSatisfied()) {
            DebugLog("ToonEdgeRenderPass::Execute: runtime context is invalid.\n");
            return false;
        }
        const RenderPassFrameInputs& inputs = context.Inputs();
        if (inputs.lighting.lightCbGpu == 0 || inputs.gbuffer.depthSrv.ptr == 0 ||
            inputs.gbuffer.normalSrv.ptr == 0 || inputs.gbuffer.specularWorkflowSrv.ptr == 0) {
            return true;
        }

        CommandList* cmdList = inputs.execution.cmdList;
        RenderPipelineStateCache& cache = *inputs.execution.pipelineStateCache;
        const Viewport& viewport = *inputs.execution.viewport;

        // Shares the contact shadow root signature: [0] t0 depth, [1] t1 GBuffer normal,
        // [2] t2 GBuffer specular workflow (toon selector in .a), [3] b1 LightCB.
        cmdList->SetGraphicsRootSignature(cache.GetContactShadowRootSignature());
        cmdList->SetPipelineState(cache.GetToonEdgePipelineState());
        DescriptorHeap* heaps[] = { inputs.execution.srvHeap };
        cmdList->SetDescriptorHeaps(1, heaps);
        cmdList->SetGraphicsRootDescriptorTable(0, inputs.gbuffer.depthSrv);
        cmdList->SetGraphicsRootDescriptorTable(1, inputs.gbuffer.normalSrv);
        cmdList->SetGraphicsRootDescriptorTable(2, inputs.gbuffer.specularWorkflowSrv);
        cmdList->SetGraphicsRootConstantBufferView(3, inputs.lighting.lightCbGpu);

        cmdList->RSSetViewports(1, &viewport);
        D3D12_RECT scissor = { 0, 0, static_cast<LONG>(viewport.Width), static_cast<LONG>(viewport.Height) };
        cmdList->RSSetScissorRects(1, &scissor);
        cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        cmdList->IASetVertexBuffers(0, 0, nullptr);
        cmdList->IASetIndexBuffer(nullptr);
#if defined(_DEBUG)
        DebugIncrementDrawCount();
#endif
        cmdList->DrawInstanced(3, 1, 0, 0);
        return true;
    }
}
