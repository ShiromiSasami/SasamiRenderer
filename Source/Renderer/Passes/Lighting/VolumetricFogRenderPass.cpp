#include "Renderer/Passes/Lighting/VolumetricFogRenderPass.h"

#include "Foundation/Tools/DebugOutput.h"
#include "Renderer/RenderGraph/RenderGraph.h"
#include "Renderer/Resources/RenderPipelineStateCache.h"
#include "Renderer/Fog/FroxelFogVolume.h"
#include "d3dx12.h"

#include <algorithm>

namespace SasamiEngine::Render
{
    void VolumetricFogRenderPass::BuildRequirements(RenderPassRequirementBuilder& builder) const
    {
        builder.RequireGraphicsBase();
        builder.RequireFrameCoordinator();
        builder.RequireFrame();
    }

    void VolumetricFogRenderPass::Setup(RenderGraphBuilder& builder) const
    {
        if (!m_settings.enabled) {
            builder.DependsOnPrevious();
            return;
        }
        builder.Read("ShadowMap");
        builder.Read("SceneDepth");
        builder.Write("SceneColor");
        builder.UseColorTarget("SceneColor");
        builder.DependsOnPrevious();
    }

    bool VolumetricFogRenderPass::Execute(const RenderPassContextView& context) const
    {
        if (!m_settings.enabled) {
            return true;
        }
        if (!context.IsSatisfied()) {
            DebugLog("VolumetricFogRenderPass::Execute: runtime context is invalid.\n");
            return false;
        }
        const RenderPassFrameInputs& inputs = context.Inputs();
        if (inputs.lighting.lightCbGpu == 0 || inputs.gbuffer.depthSrv.ptr == 0 || inputs.shadow.shadowSrv.ptr == 0) {
            return true;
        }
        CommandList* cmdList = inputs.execution.cmdList;
        RenderPipelineStateCache& cache = *inputs.execution.pipelineStateCache;
        const Viewport& viewport = *inputs.execution.viewport;

        const bool froxel = m_settings.froxel && m_froxelVolume != nullptr && m_froxelVolume->IsInitialized();
        // FogCB layout: see VolumetricFog_Common.hlsli. g_fogView.xy is overwritten for the inject draw.
        const VolumetricFogSettings& s = m_settings;
        float constants[20] = {
            s.density, s.heightFalloff, s.baseHeight, s.albedo,
            s.anisotropy, s.maxDistance, s.steps, s.sunScale,
            s.ambient[0], s.ambient[1], s.ambient[2], s.shadows ? 1.0f : 0.0f,
            viewport.Width, viewport.Height, froxel ? 1.0f : 0.0f, s.noise,
            inputs.sceneTimeSec, 0.0f, 0.0f, 0.0f,
        };
        cmdList->SetGraphicsRootSignature(cache.GetVolumetricFogRootSignature());
        DescriptorHeap* heaps[] = { inputs.execution.srvHeap };
        cmdList->SetDescriptorHeaps(1, heaps);
        cmdList->SetGraphicsRootDescriptorTable(1, inputs.gbuffer.depthSrv);
        cmdList->SetGraphicsRootDescriptorTable(2, inputs.shadow.shadowSrv);
        cmdList->SetGraphicsRootConstantBufferView(3, inputs.lighting.lightCbGpu);
        cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        cmdList->IASetVertexBuffers(0, 0, nullptr);
        cmdList->IASetIndexBuffer(nullptr);
        if (froxel) {
            cmdList->SetGraphicsRootDescriptorTable(4, m_froxelVolume->GetSrv());
            cmdList->SetGraphicsRootDescriptorTable(5, m_froxelVolume->GetUav());
        } else {
            // Unused in march mode, but every table of the root signature must hold a valid handle.
            cmdList->SetGraphicsRootDescriptorTable(4, inputs.gbuffer.depthSrv);
        }

        if (froxel) {
            // Inject + integrate: one pixel per froxel column (SceneColor stays bound, writes masked).
            float injectConstants[20];
            std::copy(constants, constants + 20, injectConstants);
            injectConstants[12] = static_cast<float>(FroxelFogVolume::WIDTH);
            injectConstants[13] = static_cast<float>(FroxelFogVolume::HEIGHT);
            cmdList->SetPipelineState(cache.GetVolumetricFogInjectPipelineState());
            cmdList->Get()->SetGraphicsRoot32BitConstants(0, 20, injectConstants, 0);
            const Viewport froxelViewport = { 0.0f, 0.0f, static_cast<float>(FroxelFogVolume::WIDTH),
                                              static_cast<float>(FroxelFogVolume::HEIGHT), 0.0f, 1.0f };
            const D3D12_RECT froxelScissor = { 0, 0, static_cast<LONG>(FroxelFogVolume::WIDTH),
                                               static_cast<LONG>(FroxelFogVolume::HEIGHT) };
            cmdList->RSSetViewports(1, &froxelViewport);
            cmdList->RSSetScissorRects(1, &froxelScissor);
#if defined(_DEBUG)
            DebugIncrementDrawCount();
#endif
            cmdList->DrawInstanced(3, 1, 0, 0);
            const D3D12_RESOURCE_BARRIER toRead = CD3DX12_RESOURCE_BARRIER::Transition(
                m_froxelVolume->GetResource(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            cmdList->ResourceBarrier(1, &toRead);
        }

        cmdList->SetPipelineState(cache.GetVolumetricFogPipelineState());
        cmdList->Get()->SetGraphicsRoot32BitConstants(0, 20, constants, 0);
        cmdList->RSSetViewports(1, &viewport);
        D3D12_RECT scissor = { 0, 0, static_cast<LONG>(viewport.Width), static_cast<LONG>(viewport.Height) };
        cmdList->RSSetScissorRects(1, &scissor);
#if defined(_DEBUG)
        DebugIncrementDrawCount();
#endif
        cmdList->DrawInstanced(3, 1, 0, 0);

        if (froxel) {
            const D3D12_RESOURCE_BARRIER toWrite = CD3DX12_RESOURCE_BARRIER::Transition(
                m_froxelVolume->GetResource(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            cmdList->ResourceBarrier(1, &toWrite);
        }
        return true;
    }
}
