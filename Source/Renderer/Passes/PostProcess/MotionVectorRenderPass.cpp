#include "Renderer/Passes/PostProcess/MotionVectorRenderPass.h"
#include "Renderer/RenderGraph/RenderGraph.h"
#include "Common/Tools/DebugOutput.h"
#include "d3dx12.h"

#include <cstring>

namespace SasamiEngine::Renderer
{
    bool MotionVectorRenderPass::EnsureResources(GraphicsDevice& device, const SrvAllocFn& allocateSrv, UINT width,
                                                 UINT height)
    {
        if (width == 0u || height == 0u) {
            return false;
        }
        if (m_target.IsValid() && m_width == width && m_height == height) {
            return true;
        }

        m_target.Reset();
        m_width = 0;
        m_height = 0;

        if (!m_rtvHeap.Get()) {
            DescriptorHeapDesc rtvHeapDesc{};
            rtvHeapDesc.NumDescriptors = 1;
            rtvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
            rtvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
            if (FAILED(device.CreateDescriptorHeap(rtvHeapDesc, m_rtvHeap))) {
                return false;
            }
            m_rtv = m_rtvHeap.GetCPUDescriptorHandleForHeapStart();
        }

        D3D12_HEAP_PROPERTIES heapProps{};
        heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;
        const D3D12_RESOURCE_DESC desc = CD3DX12_RESOURCE_DESC::Tex2D(
            FORMAT, width, height, 1, 1, 1, 0, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
        if (FAILED(device.CreateCommittedResource(&heapProps, D3D12_HEAP_FLAG_NONE, &desc,
                                                   D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, nullptr, m_target))) {
            return false;
        }
        device.CreateRenderTargetView(m_target, nullptr, m_rtv);

        if (!m_srvAllocated) {
            if (!allocateSrv || !allocateSrv(1u, m_srvCpu, m_srv)) {
                m_target.Reset();
                return false;
            }
            m_srvAllocated = true;
        }
        D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srvDesc.Format = FORMAT;
        srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Texture2D.MipLevels = 1;
        device.CreateShaderResourceView(m_target, &srvDesc, m_srvCpu);

        m_width = width;
        m_height = height;
        return true;
    }

    void MotionVectorRenderPass::SetFrameData(const float prevPV[16], const float invPV[16], const float jitterUv[2],
                                              bool historyValid)
    {
        std::memcpy(m_prevPV, prevPV, sizeof(m_prevPV));
        std::memcpy(m_invPV, invPV, sizeof(m_invPV));
        m_params[0] = jitterUv[0];
        m_params[1] = jitterUv[1];
        m_params[2] = historyValid ? 1.0f : 0.0f;
        m_params[3] = 0.0f;
    }

    void MotionVectorRenderPass::BuildRequirements(RenderPassRequirementBuilder& builder) const
    {
        builder.RequireGraphicsBase();
        builder.RequireFrameCoordinator();
        builder.RequireFrame();
    }

    void MotionVectorRenderPass::Setup(RenderGraphBuilder& builder) const
    {
        // The target is private (manual barriers in Execute), so only the depth read is declared,
        // and only while active so a default frame's graph is unchanged.
        if (m_active) {
            builder.Read("SceneDepth");
        }
        builder.DependsOnPrevious();
    }

    bool MotionVectorRenderPass::Execute(const RenderPassContextView& context) const
    {
        if (!m_active || !m_target.IsValid()) {
            return true;
        }
        if (!context.IsSatisfied()) {
            DebugLog("MotionVectorRenderPass::Execute: runtime context is invalid.\n");
            return false;
        }
        const RenderPassFrameInputs& inputs = context.Inputs();
        CommandList* cmdList = inputs.execution.cmdList;
        RenderPipelineStateCache* pipelineStateCache = inputs.execution.pipelineStateCache;
        if (!cmdList || !pipelineStateCache || !inputs.execution.frameCoordinator || !inputs.execution.frame ||
            inputs.gbuffer.depthSrv.ptr == 0 || !pipelineStateCache->GetMotionVectorPipelineState()) {
            return true;
        }

        const D3D12_RESOURCE_BARRIER toTarget = CD3DX12_RESOURCE_BARRIER::Transition(
            m_target.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
        cmdList->ResourceBarrier(1, &toTarget);

        // Sized from the target itself, which is the render size (ApplyRenderSize -> EnsureResources).
        const Viewport viewport{ 0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height), 0.0f, 1.0f };
        const Rect scissor{ 0, 0, static_cast<LONG>(m_width), static_cast<LONG>(m_height) };
        cmdList->SetGraphicsRootSignature(pipelineStateCache->GetRootSignature());
        cmdList->SetPipelineState(pipelineStateCache->GetMotionVectorPipelineState());
        cmdList->RSSetViewports(1, &viewport);
        cmdList->RSSetScissorRects(1, &scissor);
        cmdList->OMSetRenderTargets(1, &m_rtv, FALSE, nullptr);
        // The depth SRV lives in the main heap the frame already has bound (same as WatercolorRenderPass).
        cmdList->SetGraphicsRootDescriptorTable(11, inputs.gbuffer.depthSrv);
        const D3D12_GPU_VIRTUAL_ADDRESS cbGpu = inputs.execution.frameCoordinator->PushCameraCB(
            *inputs.execution.frame, m_prevPV, m_invPV, m_params, nullptr, nullptr);
        if (cbGpu != 0) {
            cmdList->SetGraphicsRootConstantBufferView(2, cbGpu);
            cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            cmdList->IASetVertexBuffers(0, 0, nullptr);
            cmdList->IASetIndexBuffer(nullptr);
#if defined(_DEBUG)
            DebugIncrementDrawCount();
#endif
            cmdList->DrawInstanced(3u, 1u, 0u, 0u);
        }

        const D3D12_RESOURCE_BARRIER toShaderResource = CD3DX12_RESOURCE_BARRIER::Transition(
            m_target.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        cmdList->ResourceBarrier(1, &toShaderResource);
        return true;
    }
}
