#include "Renderer/Passes/Lighting/ContactShadowRenderPass.h"

#include "Common/Tools/DebugOutput.h"
#include "Renderer/RenderGraph/RenderGraph.h"
#include "Renderer/Resources/RenderPipelineStateCache.h"

namespace SasamiEngine::Renderer
{
    namespace
    {
        // Graph names of the three mask targets, by RenderTargetPool contact shadow index.
        constexpr const char* TARGET_NAMES[3] = { "ContactShadowRaw", "ContactShadowBlurTemp", "ContactShadow" };
    }

    std::string_view ContactShadowRenderPass::Tag() const
    {
        switch (m_stage) {
        case Stage::Mask:  return "ContactShadowMask";
        case Stage::BlurH: return "ContactShadowBlurH";
        default:           return "ContactShadowBlurV";
        }
    }

    void ContactShadowRenderPass::BuildRequirements(RenderPassRequirementBuilder& builder) const
    {
        builder.RequireGraphicsBase();
        builder.RequireFrameCoordinator();
        builder.RequireFrame();
    }

    void ContactShadowRenderPass::Setup(RenderGraphBuilder& builder) const
    {
        if (!m_active) {
            builder.DependsOnPrevious();
            return;
        }
        const int output = static_cast<int>(m_stage);
        builder.Read("SceneDepth");
        builder.Read("GBufferNormal");
        if (m_stage != Stage::Mask) {
            builder.Read(TARGET_NAMES[output - 1]);
        }
        builder.Write(TARGET_NAMES[output]);
        builder.UseColorTarget(TARGET_NAMES[output]);
        builder.DependsOnPrevious();
    }

    bool ContactShadowRenderPass::Execute(const RenderPassContextView& context) const
    {
        if (!m_active) {
            return true;
        }
        if (!context.IsSatisfied()) {
            DebugLog("ContactShadowRenderPass::Execute: runtime context is invalid.\n");
            return false;
        }
        const RenderPassFrameInputs& inputs = context.Inputs();
        if (!inputs.contactShadow.active || inputs.lighting.lightCbGpu == 0) {
            return true;
        }

        CommandList* cmdList = inputs.execution.cmdList;
        RenderPipelineStateCache& cache = *inputs.execution.pipelineStateCache;
        const Viewport& viewport = *inputs.execution.viewport;

        ID3D12PipelineState* pso = (m_stage == Stage::Mask)  ? cache.GetContactShadowMaskPipelineState()
                                 : (m_stage == Stage::BlurH) ? cache.GetContactShadowBlurHPipelineState()
                                                             : cache.GetContactShadowBlurVPipelineState();
        // [0] t0 depth, [1] t1 GBuffer normal, [2] t2 mask to blur (the mask stage does not read it,
        // but the table still needs a valid Texture2D SRV), [3] b1 LightCB.
        const GpuDescriptorHandle maskInput = (m_stage == Stage::Mask)
            ? inputs.gbuffer.depthSrv
            : inputs.contactShadow.srv[static_cast<int>(m_stage) - 1];
        cmdList->SetGraphicsRootSignature(cache.GetContactShadowRootSignature());
        cmdList->SetPipelineState(pso);
        DescriptorHeap* heaps[] = { inputs.execution.srvHeap };
        cmdList->SetDescriptorHeaps(1, heaps);
        cmdList->SetGraphicsRootDescriptorTable(0, inputs.gbuffer.depthSrv);
        cmdList->SetGraphicsRootDescriptorTable(1, inputs.gbuffer.normalSrv);
        cmdList->SetGraphicsRootDescriptorTable(2, maskInput);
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
