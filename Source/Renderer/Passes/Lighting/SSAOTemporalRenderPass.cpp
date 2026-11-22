#include "Renderer/Passes/Lighting/SSAOTemporalRenderPass.h"

#include "Foundation/Tools/DebugOutput.h"
#include "Renderer/RenderGraph/RenderGraph.h"
#include "Renderer/Resources/RenderPipelineStateCache.h"

namespace SasamiEngine::Render
{
    void SSAOTemporalRenderPass::BuildRequirements(RenderPassRequirementBuilder& builder) const
    {
        builder.RequireGraphicsBase();
        builder.RequireCameraPV();
        builder.RequireFrameCoordinator();
        builder.RequireFrame();
    }

    void SSAOTemporalRenderPass::Setup(RenderGraphBuilder& builder) const
    {
        if (!m_active) {
            builder.DependsOnPrevious();
            return;
        }
        builder.Read("SceneDepth");
        builder.Read("SSAOBlur");
        builder.Read("SSAOTemporalHistory");
        builder.Write("SSAOTemporal");
        builder.UseColorTarget("SSAOTemporal");
        builder.DependsOnPrevious();
    }

    bool SSAOTemporalRenderPass::Execute(const RenderPassContextView& context) const
    {
        if (!m_active) {
            return true;
        }
        if (!context.IsSatisfied()) {
            DebugLog("SSAOTemporalRenderPass::Execute: runtime context is invalid.\n");
            return false;
        }
        const RenderPassFrameInputs& inputs = context.Inputs();
        if (inputs.ao.ssaoTemporalCbGpu == 0 || inputs.ao.ssaoTemporalHistorySrv.ptr == 0 ||
            inputs.ao.ssaoBlurSrv.ptr == 0) {
            return true;   // temporal accumulation off this frame
        }

        CommandList* cmdList = inputs.execution.cmdList;
        RenderPipelineStateCache& cache = *inputs.execution.pipelineStateCache;
        const Viewport& viewport = *inputs.execution.viewport;

        // Same root signature as the blur: [0] t0, [1] t1, [2] t2, [3] b0.
        cmdList->SetGraphicsRootSignature(cache.GetSsaoBlurRootSignature());
        cmdList->SetPipelineState(cache.GetSsaoTemporalPipelineState());
        DescriptorHeap* heaps[] = { inputs.execution.srvHeap };
        cmdList->SetDescriptorHeaps(1, heaps);
        cmdList->SetGraphicsRootDescriptorTable(0, inputs.ao.ssaoBlurSrv);
        cmdList->SetGraphicsRootDescriptorTable(1, inputs.gbuffer.depthSrv);
        cmdList->SetGraphicsRootDescriptorTable(2, inputs.ao.ssaoTemporalHistorySrv);
        cmdList->SetGraphicsRootConstantBufferView(3, inputs.ao.ssaoTemporalCbGpu);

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
