#include "Renderer/Passes/Lighting/VolumetricFogRenderPass.h"

import Sasami.Common;
#include "Renderer/RenderGraph/RenderGraph.h"
#include "Renderer/Resources/RenderPipelineStateCache.h"
#include "Renderer/Fog/FroxelFogVolume.h"
#include "Renderer/Fluid/FluidHeightfieldSim.h"
#include "Renderer/Fluid/WaterFogSheet.h"
#include "Renderer/Fluid/WindHazeField.h"
#include "Renderer/Scene/LightSystem.h"
#include "d3dx12.h"

#include <algorithm>
#include <cmath>

namespace SasamiEngine::inline Renderer
{
    namespace
    {
        constexpr UINT kConstantCount = 44;   // FogCB root constants (RenderPipelineStateCacheVolumetricFog.cpp)
    }

    void VolumetricFogRenderPass::BuildRequirements(RenderPassRequirementBuilder& builder) const
    {
        builder.RequireGraphicsBase();
        builder.RequireFrameConstants();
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
            m_historyValid = false;   // the history goes stale while the fog is off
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
        const bool temporal = froxel && m_settings.temporal && m_settings.temporalBlend > 0.0f && inputs.camera.pv != nullptr;
        if (!temporal) {
            m_historyValid = false;
        }
        // VF-1c depth jitter: golden-ratio sequence over frames (low discrepancy in 1D).
        const float jitter = temporal ? std::fmod(static_cast<float>(m_frameCounter) * 0.6180339887f, 1.0f) : 0.0f;
        ++m_frameCounter;

        // VF-2: the point/spot light buffers of this frame. Without them the local-light term stays off.
        D3D12_GPU_VIRTUAL_ADDRESS pointLightsGpu = 0;
        D3D12_GPU_VIRTUAL_ADDRESS spotLightsGpu = 0;
        if (LightSystem::FrameResources* frameLight = inputs.lighting.frameLight) {
            const Resource* points = frameLight->GetPointLightResource();
            const Resource* spots = frameLight->GetSpotLightResource();
            if (points && points->IsValid() && spots && spots->IsValid()) {
                pointLightsGpu = points->GetGPUVirtualAddress();
                spotLightsGpu = spots->GetGPUVirtualAddress();
            }
        }
        const float localLights = (pointLightsGpu != 0 && spotLightsGpu != 0) ? (std::max)(m_settings.localLights, 0.0f) : 0.0f;
        // VF-2b: the spot and point SRVs view the same local shadow atlas (ShadowMapManager); it is not a
        // render graph resource and stays readable by pixel shaders after the shadow pass, as for
        // DeferredLighting.
        const GpuDescriptorHandle localShadowSrv = inputs.shadow.spotShadowSrv;
        const bool localShadows = localLights > 0.0f && m_settings.localShadows && localShadowSrv.ptr != 0;

        // FG-1: water fog sheet. Without the heightfield buffer t7 gets the sheet buffer (any valid
        // address); the shade CB then says "no heights" and the shader uses the rest surface.
        D3D12_GPU_VIRTUAL_ADDRESS sheetCbGpu = 0;
        D3D12_GPU_VIRTUAL_ADDRESS sheetStateGpu = 0;
        D3D12_GPU_VIRTUAL_ADDRESS waterHeightGpu = 0;
        if (m_waterFogSheet && m_waterFogSheet->IsActive()) {
            sheetCbGpu = m_waterFogSheet->GetShadeCBGpuVA();
            sheetStateGpu = m_waterFogSheet->GetStateGpuVA();
            waterHeightGpu = (m_water && m_water->IsInitialized()) ? m_water->GetCurrentHeightGpuVA() : 0;
            if (waterHeightGpu == 0) {
                waterHeightGpu = sheetStateGpu;
            }
        }
        const bool waterFog = sheetCbGpu != 0 && sheetStateGpu != 0;
        // FG-2: wind haze (t9, a table; the shader reads it only with bit 2 of g_fogExtra.z).
        const bool windHaze = m_windHaze && m_windHaze->IsActive();
        const float extraMedia = (waterFog ? 1.0f : 0.0f) + (windHaze ? 2.0f : 0.0f);

        // FogCB layout: see VolumetricFog_Common.hlsli. g_fogView.xy is overwritten for the inject draw.
        const VolumetricFogSettings& s = m_settings;
        float constants[kConstantCount] = {
            s.density, s.heightFalloff, s.baseHeight, s.albedo,
            s.anisotropy, s.maxDistance, s.steps, s.sunScale,
            s.ambient[0], s.ambient[1], s.ambient[2], s.shadows ? 1.0f : 0.0f,
            viewport.Width, viewport.Height, froxel ? 1.0f : 0.0f, s.noise,
            inputs.sceneTimeSec, localLights, extraMedia, localShadows ? 1.0f : 0.0f,
        };
        if (temporal) {
            std::copy(m_prevPV, m_prevPV + 16, constants + 20);
            constants[36] = m_prevCameraPos[0];
            constants[37] = m_prevCameraPos[1];
            constants[38] = m_prevCameraPos[2];
            constants[39] = std::clamp(s.temporalBlend, 0.001f, 1.0f);
            constants[40] = jitter;
            constants[41] = m_historyValid ? 1.0f : 0.0f;
            constants[42] = s.historyReject ? 1.0f : 0.0f;
        }
        constants[43] = s.lightCulling ? 1.0f : 0.0f;
        cmdList->SetGraphicsRootSignature(cache.GetVolumetricFogRootSignature());
        DescriptorHeap* heaps[] = { inputs.execution.srvHeap };
        cmdList->SetDescriptorHeaps(1, heaps);
        cmdList->SetGraphicsRootDescriptorTable(1, inputs.gbuffer.depthSrv);
        cmdList->SetGraphicsRootDescriptorTable(2, inputs.shadow.shadowSrv);
        cmdList->SetGraphicsRootConstantBufferView(3, inputs.lighting.lightCbGpu);
        cmdList->SetGraphicsRootShaderResourceView(8, pointLightsGpu);
        cmdList->SetGraphicsRootShaderResourceView(9, spotLightsGpu);
        if (waterFog) {
            cmdList->SetGraphicsRootConstantBufferView(10, sheetCbGpu);
            cmdList->SetGraphicsRootShaderResourceView(11, sheetStateGpu);
            cmdList->SetGraphicsRootShaderResourceView(12, waterHeightGpu);
        }
        cmdList->SetGraphicsRootDescriptorTable(13, localShadows ? localShadowSrv : inputs.shadow.shadowSrv);
        // Unused while the haze is off, but every table must hold a valid handle (as tables 4 / 6 in march mode).
        cmdList->SetGraphicsRootDescriptorTable(14, windHaze ? m_windHaze->GetStateSrv() : inputs.gbuffer.depthSrv);
        cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        cmdList->IASetVertexBuffers(0, 0, nullptr);
        cmdList->IASetIndexBuffer(nullptr);
        if (froxel) {
            cmdList->SetGraphicsRootDescriptorTable(4, m_froxelVolume->GetSrv());
            cmdList->SetGraphicsRootDescriptorTable(5, m_froxelVolume->GetUav());
            cmdList->SetGraphicsRootDescriptorTable(6, m_froxelVolume->GetHistoryReadSrv());
            cmdList->SetGraphicsRootDescriptorTable(7, m_froxelVolume->GetHistoryWriteUav());
        } else {
            // Unused in march mode, but every table of the root signature must hold a valid handle.
            cmdList->SetGraphicsRootDescriptorTable(4, inputs.gbuffer.depthSrv);
            cmdList->SetGraphicsRootDescriptorTable(6, inputs.gbuffer.depthSrv);
        }

        if (froxel) {
            // Inject + integrate: one pixel per froxel column (SceneColor stays bound, writes masked).
            float injectConstants[kConstantCount];
            std::copy(constants, constants + kConstantCount, injectConstants);
            injectConstants[12] = static_cast<float>(FroxelFogVolume::WIDTH);
            injectConstants[13] = static_cast<float>(FroxelFogVolume::HEIGHT);
            cmdList->SetPipelineState(cache.GetVolumetricFogInjectPipelineState());
            cmdList->Get()->SetGraphicsRoot32BitConstants(0, kConstantCount, injectConstants, 0);
            // The previous history is sampled in this draw; the current one is written.
            const D3D12_RESOURCE_BARRIER historyToRead = CD3DX12_RESOURCE_BARRIER::Transition(
                m_froxelVolume->GetHistoryReadResource(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            cmdList->ResourceBarrier(1, &historyToRead);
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
            const D3D12_RESOURCE_BARRIER afterInject[2] = {
                CD3DX12_RESOURCE_BARRIER::Transition(m_froxelVolume->GetResource(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                                                     D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE),
                CD3DX12_RESOURCE_BARRIER::Transition(m_froxelVolume->GetHistoryReadResource(),
                                                     D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                     D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
            };
            cmdList->ResourceBarrier(2, afterInject);
            if (temporal) {
                m_froxelVolume->SwapHistory();
                std::copy(inputs.camera.pv, inputs.camera.pv + 16, m_prevPV);
                m_prevCameraPos[0] = inputs.camera.pos[0];
                m_prevCameraPos[1] = inputs.camera.pos[1];
                m_prevCameraPos[2] = inputs.camera.pos[2];
                m_historyValid = true;
            }
        }

        cmdList->SetPipelineState(cache.GetVolumetricFogPipelineState());
        cmdList->Get()->SetGraphicsRoot32BitConstants(0, kConstantCount, constants, 0);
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
