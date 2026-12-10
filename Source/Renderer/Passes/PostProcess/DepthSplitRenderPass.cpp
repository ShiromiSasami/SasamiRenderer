#include "Renderer/Passes/PostProcess/DepthSplitRenderPass.h"
#include "Renderer/RenderGraph/RenderGraph.h"
import Sasami.Common;

#include <algorithm>
#include <cmath>

namespace SasamiEngine::inline Renderer
{
    void DepthSplitRenderPass::BuildRequirements(RenderPassRequirementBuilder& builder) const
    {
        builder.RequireGraphicsBase();
        builder.RequireFrameConstants();
    }

    void DepthSplitRenderPass::Setup(RenderGraphBuilder& builder) const
    {
        // The reads are declared only while the view is on, so a default frame's graph is unchanged.
        // Depth is read by every mode (the sky stays black on the GBuffer views).
        if (m_enabled) {
            builder.Read("SceneDepth");
            switch (m_view) {
            case SplitViewMode::Albedo:           builder.Read("GBufferAlbedo"); break;
            case SplitViewMode::Normal:           builder.Read("GBufferNormal"); break;
            case SplitViewMode::Roughness:
            case SplitViewMode::Metallic:
            case SplitViewMode::MaterialAO:       builder.Read("GBufferMaterial"); break;
            case SplitViewMode::Emissive:         builder.Read("GBufferEmissive"); break;
            case SplitViewMode::SpecularWorkflow:
            case SplitViewMode::ShadingModel:     builder.Read("GBufferSpecularWorkflow"); break;
            case SplitViewMode::RuntimeAO:
                // Whichever of these the frame imported; the raw SSAO is bound when SSAOBlur is missing
                // (Renderer.cpp screenSpaceAoSrv).
                builder.Read("SSAO");
                builder.Read("SSAOBlur");
                builder.Read("SSAOTemporal");
                break;
            default: break;
            }
        }
        builder.Write("BackBuffer");
        builder.UseColorTarget("BackBuffer");
        builder.DependsOnPrevious();
    }

    bool DepthSplitRenderPass::Execute(const RenderPassContextView& context) const
    {
        if (!context.IsSatisfied()) {
            DebugLog("DepthSplitRenderPass::Execute: runtime context is invalid.\n");
            return false;
        }
        if (!m_enabled || !m_backBufferResource) {
            return true;
        }
        // The PSO's RTV format must match the bound RTV; HDR10 back buffers are skipped (as Watercolor).
        if (m_backBufferResource->GetDesc().Format != DXGI_FORMAT_R8G8B8A8_UNORM) {
            static bool s_warned = false;
            if (!s_warned) {
                s_warned = true;
                OutputDebugStringA("DepthSplitRenderPass: back buffer is not R8G8B8A8_UNORM; pass skipped.\n");
            }
            return true;
        }

        const RenderPassFrameInputs& inputs = context.Inputs();
        CommandList* cmdList = inputs.execution.cmdList;
        RenderPipelineStateCache* pipelineStateCache = inputs.execution.pipelineStateCache;
        if (!cmdList || !pipelineStateCache || !inputs.execution.outputViewport || !inputs.execution.outputScissorRect ||
            !inputs.execution.frameConstants || inputs.gbuffer.depthSrv.ptr == 0) {
            return true;
        }
        // The texture the selected view reads (t0); depth itself for the depth view.
        GpuDescriptorHandle viewSrv = inputs.gbuffer.depthSrv;
        switch (m_view) {
        case SplitViewMode::Albedo:           viewSrv = inputs.gbuffer.albedoSrv; break;
        case SplitViewMode::Normal:           viewSrv = inputs.gbuffer.normalSrv; break;
        case SplitViewMode::Roughness:
        case SplitViewMode::Metallic:
        case SplitViewMode::MaterialAO:       viewSrv = inputs.gbuffer.materialSrv; break;
        case SplitViewMode::Emissive:         viewSrv = inputs.gbuffer.emissiveSrv; break;
        case SplitViewMode::SpecularWorkflow:
        case SplitViewMode::ShadingModel:     viewSrv = inputs.gbuffer.specularWorkflowSrv; break;
        case SplitViewMode::RuntimeAO:        viewSrv = inputs.ao.screenSpaceAoSrv; break;
        default: break;
        }
        if (viewSrv.ptr == 0) {
            return true;
        }

        // Scissor from one pixel left of the divider (the 2 px line) to the right edge.
        const Viewport& viewport = *inputs.execution.outputViewport;
        const float dividerX = std::floor(viewport.TopLeftX + std::clamp(m_position, 0.0f, 1.0f) * viewport.Width);
        Rect scissor = *inputs.execution.outputScissorRect;
        scissor.left = (std::max)(scissor.left, static_cast<LONG>(dividerX) - 1);
        if (scissor.left >= scissor.right) {
            return true;
        }

        cmdList->SetGraphicsRootSignature(pipelineStateCache->GetRootSignature());
        cmdList->SetPipelineState(pipelineStateCache->GetDepthSplitPipelineState());
        cmdList->RSSetViewports(1, &viewport);
        cmdList->RSSetScissorRects(1, &scissor);
        cmdList->SetGraphicsRootDescriptorTable(0, viewSrv);
        cmdList->SetGraphicsRootDescriptorTable(11, inputs.gbuffer.depthSrv);

        static const float kIdentity[16] = {
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f,
        };
        const float nearClip = (std::max)(m_nearClip, 1e-4f);
        const float farClip = (std::max)(m_farClip, nearClip * 1.001f);
        const float range = (std::max)(m_range, nearClip * 1.001f);
        const float params0[4] = { dividerX, nearClip, farClip, range };
        const float params1[4] = { static_cast<float>(static_cast<int>(m_view)), 0.0f, 0.0f, 0.0f };
        const float zero[4] = {};
        const D3D12_GPU_VIRTUAL_ADDRESS cbGpu = inputs.execution.frameConstants->PushCameraCB(
            kIdentity, kIdentity, params0, params1, zero);
        if (cbGpu == 0) {
            return true;
        }
        cmdList->SetGraphicsRootConstantBufferView(2, cbGpu);

        cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        cmdList->IASetVertexBuffers(0, 0, nullptr);
        cmdList->IASetIndexBuffer(nullptr);
#if defined(_DEBUG)
        DebugIncrementDrawCount();
#endif
        cmdList->DrawInstanced(3u, 1u, 0u, 0u);
        return true;
    }
}
