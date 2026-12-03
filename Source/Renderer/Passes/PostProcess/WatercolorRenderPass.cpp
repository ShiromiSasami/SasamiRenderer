#include "Renderer/Passes/PostProcess/WatercolorRenderPass.h"
#include "Renderer/RenderGraph/RenderGraph.h"
#include "Common/Tools/DebugOutput.h"
#include "d3dx12.h"

namespace SasamiEngine::Renderer
{
    bool WatercolorRenderPass::EnsureResources(GraphicsDevice& device, const SrvAllocFn& allocateSrv, UINT width, UINT height)
    {
        if (!m_settings.enabled || width == 0u || height == 0u) {
            return false;
        }
        // CopyResource needs identical formats, so the copy follows the back buffer's own format.
        const DXGI_FORMAT inputFormat = m_backBufferResource
            ? m_backBufferResource->GetDesc().Format
            : DXGI_FORMAT_R8G8B8A8_UNORM;
        if (m_inputCopyTexture.IsValid() && m_width == width && m_height == height && m_inputFormat == inputFormat) {
            return true;
        }

        m_inputCopyTexture.Reset();
        m_inputFormat = DXGI_FORMAT_UNKNOWN;
        m_width = 0;
        m_height = 0;

        D3D12_HEAP_PROPERTIES heapProps{};
        heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;

        const D3D12_RESOURCE_DESC desc = CD3DX12_RESOURCE_DESC::Tex2D(
            inputFormat, width, height, 1, 1);

        if (FAILED(device.CreateCommittedResource(&heapProps, D3D12_HEAP_FLAG_NONE, &desc,
                                                   D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                   nullptr, m_inputCopyTexture))) {
            return false;
        }

        if (!m_srvAllocated) {
            if (!allocateSrv || !allocateSrv(1u, m_inputCopySrvCpu, m_inputCopySrv)) {
                m_inputCopyTexture.Reset();
                return false;
            }
            m_srvAllocated = true;
        }

        D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srvDesc.Format = inputFormat;
        srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Texture2D.MipLevels = 1;
        device.CreateShaderResourceView(m_inputCopyTexture, &srvDesc, m_inputCopySrvCpu);

        m_width = width;
        m_height = height;
        m_inputFormat = inputFormat;
        return true;
    }

    void WatercolorRenderPass::BuildRequirements(RenderPassRequirementBuilder& builder) const
    {
        builder.RequireGraphicsBase();
        builder.RequireFrameCoordinator();
        builder.RequireFrame();
    }

    void WatercolorRenderPass::Setup(RenderGraphBuilder& builder) const
    {
        // The depth read is declared only while the effect is on, so a default frame's graph is
        // unchanged. The private copy is filled by a manual CopyResource (see FxaaRenderPass).
        if (m_settings.enabled) {
            builder.Read("SceneDepth");
        }
        builder.Write("BackBuffer");
        builder.UseColorTarget("BackBuffer");
        builder.DependsOnPrevious();
    }

    bool WatercolorRenderPass::Execute(const RenderPassContextView& context) const
    {
        if (!context.IsSatisfied()) {
            DebugLog("WatercolorRenderPass::Execute: runtime context is invalid.\n");
            return false;
        }
        if (!m_settings.enabled) {
            return true;
        }
        if (!m_inputCopyTexture.IsValid() || !m_backBufferResource) {
            return true;
        }
        // The PSO's RTV format must match the bound RTV. The effect is defined on SDR display
        // values, so HDR10 (PQ) back buffers are skipped rather than stylized wrongly.
        if (m_inputFormat != DXGI_FORMAT_R8G8B8A8_UNORM) {
            static bool s_warned = false;
            if (!s_warned) {
                s_warned = true;
                OutputDebugStringA("WatercolorRenderPass: back buffer is not R8G8B8A8_UNORM; pass skipped.\n");
            }
            return true;
        }

        const RenderPassFrameInputs& inputs = context.Inputs();
        CommandList* cmdList = inputs.execution.cmdList;
        RenderPipelineStateCache* pipelineStateCache = inputs.execution.pipelineStateCache;
        if (!cmdList || !pipelineStateCache || !inputs.execution.outputViewport || !inputs.execution.outputScissorRect ||
            !inputs.execution.frameCoordinator || !inputs.execution.frame || inputs.gbuffer.depthSrv.ptr == 0) {
            return true;
        }

        D3D12_RESOURCE_BARRIER preCopy[] = {
            CD3DX12_RESOURCE_BARRIER::Transition(m_backBufferResource,
                                                 D3D12_RESOURCE_STATE_RENDER_TARGET,
                                                 D3D12_RESOURCE_STATE_COPY_SOURCE),
            CD3DX12_RESOURCE_BARRIER::Transition(m_inputCopyTexture.Get(),
                                                 D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                 D3D12_RESOURCE_STATE_COPY_DEST),
        };
        cmdList->ResourceBarrier(_countof(preCopy), preCopy);
        cmdList->Get()->CopyResource(m_inputCopyTexture.Get(), m_backBufferResource);

        D3D12_RESOURCE_BARRIER postCopy[] = {
            CD3DX12_RESOURCE_BARRIER::Transition(m_inputCopyTexture.Get(),
                                                 D3D12_RESOURCE_STATE_COPY_DEST,
                                                 D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE),
            CD3DX12_RESOURCE_BARRIER::Transition(m_backBufferResource,
                                                 D3D12_RESOURCE_STATE_COPY_SOURCE,
                                                 D3D12_RESOURCE_STATE_RENDER_TARGET),
        };
        cmdList->ResourceBarrier(_countof(postCopy), postCopy);

        cmdList->SetGraphicsRootSignature(pipelineStateCache->GetRootSignature());
        cmdList->SetPipelineState(pipelineStateCache->GetWatercolorPipelineState());
        cmdList->RSSetViewports(1, inputs.execution.outputViewport);
        cmdList->RSSetScissorRects(1, inputs.execution.outputScissorRect);

        // Both SRVs live in the main heap the frame already has bound.
        cmdList->SetGraphicsRootDescriptorTable(0, m_inputCopySrv);
        cmdList->SetGraphicsRootDescriptorTable(11, inputs.gbuffer.depthSrv);

        static const float kIdentity[16] = {
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f,
        };
        const WatercolorSettings& s = m_settings;
        const float params0[4] = {
            1.0f / static_cast<float>(m_width), 1.0f / static_cast<float>(m_height),
            s.density, s.edgeDarkening,
        };
        const float params1[4] = { s.edgeWidthPx, s.granulation, s.bleed, s.bleedRadiusPx };
        const float params2[4] = { s.bleedDepth, s.paperScalePx, s.paperShade, 0.0f };
        const float params3[4] = { s.paperColor[0], s.paperColor[1], s.paperColor[2], 0.0f };
        const float params4[4] = { s.wobblePx, s.wobbleScalePx, s.dryBrush, 0.0f };
        const D3D12_GPU_VIRTUAL_ADDRESS cbGpu = inputs.execution.frameCoordinator->PushCameraCB(
            *inputs.execution.frame, kIdentity, kIdentity, params0, params1, params2, params3, params4);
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
