#include "Renderer/Passes/Lighting/SubsurfaceScatteringRenderPass.h"

import Sasami.Common;
#include "Renderer/RenderGraph/RenderGraph.h"
#include "Renderer/Resources/RenderPipelineStateCache.h"

namespace SasamiEngine::inline Renderer
{
    namespace
    {
        // Graph names of the two subsurface targets, by RenderTargetPool subsurface index.
        constexpr const char* TARGET_NAMES[2] = { "SubsurfaceDiffuse", "SubsurfaceBlurTemp" };
    }

    std::string_view SubsurfaceScatteringRenderPass::Tag() const
    {
        return (m_stage == Stage::BlurH) ? "SubsurfaceBlurH" : "SubsurfaceBlurV";
    }

    void SubsurfaceScatteringRenderPass::BuildRequirements(RenderPassRequirementBuilder& builder) const
    {
        builder.RequireGraphicsBase();
        builder.RequireFrameConstants();
    }

    void SubsurfaceScatteringRenderPass::Setup(RenderGraphBuilder& builder) const
    {
        if (!m_active) {
            builder.DependsOnPrevious();
            return;
        }
        const int input = static_cast<int>(m_stage);
        builder.Read("SceneDepth");
        builder.Read("GBufferNormal");
        builder.Read("GBufferSpecularWorkflow");
        builder.Read(TARGET_NAMES[input]);
        const char* output = (m_stage == Stage::BlurH) ? TARGET_NAMES[1] : "SceneColor";
        builder.Write(output);
        builder.UseColorTarget(output);
        builder.DependsOnPrevious();
    }

    bool SubsurfaceScatteringRenderPass::Execute(const RenderPassContextView& context) const
    {
        if (!m_active) {
            return true;
        }
        if (!context.IsSatisfied()) {
            DebugLog("SubsurfaceScatteringRenderPass::Execute: runtime context is invalid.\n");
            return false;
        }
        const RenderPassFrameInputs& inputs = context.Inputs();
        if (!inputs.subsurface.active || inputs.lighting.lightCbGpu == 0) {
            return true;
        }

        CommandList* cmdList = inputs.execution.cmdList;
        RenderPipelineStateCache& cache = *inputs.execution.pipelineStateCache;
        const Viewport& viewport = *inputs.execution.viewport;

        ID3D12PipelineState* pso = (m_stage == Stage::BlurH) ? cache.GetSubsurfaceBlurHPipelineState()
                                                             : cache.GetSubsurfaceBlurVPipelineState();
        // [0] t0 depth, [1] t1 GBuffer normal, [2] t2 diffuse to blur, [3] t3 GBuffer specular workflow
        // (selector + radius ratios), [4] b1 LightCB.
        cmdList->SetGraphicsRootSignature(cache.GetSubsurfaceRootSignature());
        cmdList->SetPipelineState(pso);
        DescriptorHeap* heaps[] = { inputs.execution.srvHeap };
        cmdList->SetDescriptorHeaps(1, heaps);
        cmdList->SetGraphicsRootDescriptorTable(0, inputs.gbuffer.depthSrv);
        cmdList->SetGraphicsRootDescriptorTable(1, inputs.gbuffer.normalSrv);
        cmdList->SetGraphicsRootDescriptorTable(2, inputs.subsurface.srv[static_cast<int>(m_stage)]);
        cmdList->SetGraphicsRootDescriptorTable(3, inputs.gbuffer.specularWorkflowSrv);
        cmdList->SetGraphicsRootConstantBufferView(4, inputs.lighting.lightCbGpu);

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
