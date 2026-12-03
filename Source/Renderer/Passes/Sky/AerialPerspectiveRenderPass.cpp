#include "Renderer/Passes/Sky/AerialPerspectiveRenderPass.h"

#include "Common/Tools/DebugOutput.h"
#include "Renderer/RenderGraph/RenderGraph.h"
#include "Renderer/Resources/RenderPipelineStateCache.h"
#include "Renderer/Scene/AtmosphereSkyGenerator.h"

#include <algorithm>

namespace SasamiEngine::Renderer
{
    namespace
    {
        constexpr UINT kConstantCount = 24;   // AerialCB in AerialPerspective_PS.hlsl (<= the 44 of the fog root signature)
    }

    void AerialPerspectiveRenderPass::BuildRequirements(RenderPassRequirementBuilder& builder) const
    {
        builder.RequireGraphicsBase();
        builder.RequireFrameCoordinator();
        builder.RequireFrame();
    }

    void AerialPerspectiveRenderPass::Setup(RenderGraphBuilder& builder) const
    {
        if (!IsActive()) {
            builder.DependsOnPrevious();
            return;
        }
        builder.Read("SceneDepth");
        builder.Write("SceneColor");
        builder.UseColorTarget("SceneColor");
        builder.DependsOnPrevious();
    }

    bool AerialPerspectiveRenderPass::Execute(const RenderPassContextView& context) const
    {
        if (!IsActive()) {
            return true;
        }
        if (!context.IsSatisfied()) {
            DebugLog("AerialPerspectiveRenderPass::Execute: runtime context is invalid.\n");
            return false;
        }
        const RenderPassFrameInputs& inputs = context.Inputs();
        if (inputs.gbuffer.depthSrv.ptr == 0 || inputs.camera.invPv == nullptr || inputs.camera.pos == nullptr) {
            return true;
        }
        CommandList* cmdList = inputs.execution.cmdList;
        RenderPipelineStateCache& cache = *inputs.execution.pipelineStateCache;
        const Viewport& viewport = *inputs.execution.viewport;

        float constants[kConstantCount] = {};
        std::copy(inputs.camera.invPv, inputs.camera.invPv + 16, constants);
        constants[16] = inputs.camera.pos[0];
        constants[17] = inputs.camera.pos[1];
        constants[18] = inputs.camera.pos[2];
        constants[19] = 0.001f * (std::max)(m_settings.distanceScale, 0.0f);
        constants[20] = (std::max)(m_settings.maxKm, 1e-3f);
        constants[21] = (std::max)(m_settings.startKm, 0.0f);
        constants[22] = static_cast<float>(AtmosphereSkyGenerator::kAerialSize);

        cmdList->SetGraphicsRootSignature(cache.GetVolumetricFogRootSignature());
        DescriptorHeap* heaps[] = { inputs.execution.srvHeap };
        cmdList->SetDescriptorHeaps(1, heaps);
        cmdList->SetPipelineState(cache.GetAerialPerspectivePipelineState());
        cmdList->Get()->SetGraphicsRoot32BitConstants(0, kConstantCount, constants, 0);
        cmdList->SetGraphicsRootDescriptorTable(1, inputs.gbuffer.depthSrv);
        cmdList->SetGraphicsRootDescriptorTable(4, m_volumeSrv);
        cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        cmdList->IASetVertexBuffers(0, 0, nullptr);
        cmdList->IASetIndexBuffer(nullptr);
        cmdList->RSSetViewports(1, &viewport);
        D3D12_RECT scissor = { 0, 0, static_cast<LONG>(viewport.Width), static_cast<LONG>(viewport.Height) };
        cmdList->RSSetScissorRects(1, &scissor);
#if defined(_DEBUG)
        DebugIncrementDrawCount();
#endif
        cmdList->DrawInstanced(3, 1, 0, 0);
        return true;
    }
}
