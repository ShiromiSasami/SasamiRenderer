// RendererGraphicsCommands.cpp
// Renderer D3D12 low-level commands: back buffer transitions, target binding,
// reflection composite, tone mapping, history capture, and frame submit.
#define NOMINMAX
#include "Renderer/Runtime/Renderer.h"
#include "Renderer/Runtime/NativeBackendFrame.h"
import Sasami.Common;
#include "Renderer/Scene/SceneSynchronizer.h"
#include "Renderer/Scene/EnvironmentManager.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <windows.h>
#include <windowsx.h>

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

#include "Renderer/Utilities/ResourceUploadUtility.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"
#include "Renderer/Passes/PostProcess/MotionVectorRenderPass.h"
#include "Renderer/Passes/PostProcess/TemporalUpscaler.h"
#include "d3dx12.h"

using namespace std;

namespace SasamiEngine::inline Renderer::Runtime
{
    namespace
    {
        // The state the transparent scene-colour history texture is actually in; see the barrier
        // below for why it is not PIXEL alone.
        constexpr D3D12_RESOURCE_STATES kHistoryReadState =
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    }

    void RenderEngine::TransitionBackBufferToRenderTarget(CommandList* cmdList, UINT backIndex)
    {
        D3D12_RESOURCE_BARRIER barrier = {};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
        const auto* backBuffer = m_renderTargetPool.GetSwapChainBufferResource(backIndex);
        barrier.Transition.pResource = backBuffer ? backBuffer->Get() : nullptr;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        cmdList->ResourceBarrier(1, &barrier);
    }

    void RenderEngine::BindMainTargets(CommandList* cmdList, UINT backIndex)
    {
        auto rtvHandle = m_renderTargetPool.GetSwapChainBufferRtv(backIndex);
        auto dsvMain = m_renderTargetPool.GetDepthDsv();
        cmdList->OMSetRenderTargets(1, &rtvHandle, FALSE, &dsvMain);
    }

    void RenderEngine::ClearAndBindMainTargets(CommandList* cmdList, UINT backIndex)
    {
        BindMainTargets(cmdList, backIndex);
        auto rtvHandle = m_renderTargetPool.GetSwapChainBufferRtv(backIndex);
        auto dsvMain = m_renderTargetPool.GetDepthDsv();
        const FLOAT clearColor[] = { 0.2f, 0.2f, 0.2f, 1.0f };
        cmdList->ClearRenderTargetView(rtvHandle, clearColor, 0, nullptr);
        cmdList->ClearDepthStencilView(dsvMain, D3D12_CLEAR_FLAG_DEPTH, 0.0f, 0, 0, nullptr); // Reverse-Z: far plane clears to 0.0, near plane is 1.0
    }

    // SWRT execution methods moved to SWRTExecutor.cpp

    Texture* RenderEngine::CreateTextureFromRgba8Data(const CpuTextureRgba8& src,
                                                  CommandList* cmdList,
                                                  std::vector<Resource>& uploads)
    {
        if (src.pixels.empty() || src.width == 0 || src.height == 0 || !cmdList) {
            return nullptr;
        }

        Resource texture;
        Resource upload;
        if (!ResourceUploadUtility::CreateTexture2DFromRgba8(*m_device,
                                                             cmdList,
                                                             src.pixels.data(),
                                                             src.width,
                                                             src.height,
                                                             texture,
                                                             upload)) {
            return nullptr;
        }

        CpuDescriptorHandle cpu{};
        GpuDescriptorHandle gpu{};
        if (!m_srvAllocator.Allocate(1, cpu, gpu)) {
            return nullptr;
        }

        D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
        srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Texture2D.MipLevels = 1;
        m_device->CreateShaderResourceView(texture, &srvDesc, cpu);

        auto texObj = std::make_unique<Texture>();
        texObj->resource = texture;
        texObj->srv = gpu;
        texObj->desc.width = src.width;
        texObj->desc.height = src.height;
        texObj->desc.mips = 1;
        texObj->desc.format = DXGI_FORMAT_R8G8B8A8_UNORM;

        uploads.push_back(upload);
        m_defaultTextures.push_back(std::move(texObj));
        return m_defaultTextures.back().get();
    }

    bool RenderEngine::SupportsViewOutput() const
    {
        return m_device && !UsesNativeBackendFrame(*m_device) && m_device->GetDevice() != nullptr;
    }

    void RenderEngine::SetViewOutput(bool enabled, UINT width, UINT height, UINT slots)
    {
        enabled = enabled && SupportsViewOutput() && width > 0 && height > 0;
        slots = slots >= 2 ? 2u : 1u;
        if (!enabled) {
            if (!m_viewOutputEnabled) {
                return;
            }
            // The UI may still sample them, and passes of frames in flight write them.
            m_device->WaitForGPU();
            m_renderTargetPool.SetBackBufferOverride(nullptr, {});
            for (ViewOutputTarget& target : m_viewOutputs) {
                target.Release();
            }
            m_viewOutputEnabled = false;
            m_viewOutputSlot = 0;
            ApplyRenderSize(m_windowWidth, m_windowHeight);
            return;
        }
        const DXGI_FORMAT format = m_hdrOutputActive ? DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
        bool unchanged = m_viewOutputEnabled && m_viewOutputSlots == slots;
        for (UINT i = 0; unchanged && i < slots; ++i) {
            const ViewOutputTarget& target = m_viewOutputs[i];
            unchanged = target.IsValid() && target.Width() == width && target.Height() == height && target.Format() == format;
        }
        if (unchanged) {
            return;
        }
        m_device->WaitForGPU();
        bool ok = true;
        for (UINT i = 0; i < 2; ++i) {
            if (i < slots) {
                ok = ok && m_viewOutputs[i].Ensure(m_device->GetDevice(), width, height, format);
            } else {
                m_viewOutputs[i].Release();
            }
        }
        if (!ok) {
            DebugLog("Renderer::SetViewOutput: view target creation failed; staying on the swap chain.\n");
            m_renderTargetPool.SetBackBufferOverride(nullptr, {});
            for (ViewOutputTarget& target : m_viewOutputs) {
                target.Release();
            }
            m_viewOutputEnabled = false;
            ApplyRenderSize(m_windowWidth, m_windowHeight);
            return;
        }
        m_viewOutputSlots = slots;
        m_viewOutputSlot = m_viewOutputSlot < slots ? m_viewOutputSlot : 0;
        m_renderTargetPool.SetBackBufferOverride(&m_viewOutputs[m_viewOutputSlot].Texture(), m_viewOutputs[m_viewOutputSlot].Rtv());
        m_viewOutputEnabled = true;
        ApplyRenderSize(width, height);
    }

    void RenderEngine::SelectViewOutputSlot(UINT slot)
    {
        if (!m_viewOutputEnabled || slot >= m_viewOutputSlots || slot == m_viewOutputSlot) {
            return;
        }
        m_viewOutputSlot = slot;
        m_renderTargetPool.SetBackBufferOverride(&m_viewOutputs[slot].Texture(), m_viewOutputs[slot].Rtv());
        // The histories hold the other view's last frame.
        m_sceneColorHistoryValid = false;
        m_ssaoTemporalHistoryValid = false;
        m_motionVectorHistoryValid = false;
    }

    void RenderEngine::TransitionBackBufferToPresent(CommandList* cmdList, UINT backIndex)
    {
        D3D12_RESOURCE_BARRIER barrier = {};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
        const auto* backBuffer = m_renderTargetPool.GetSwapChainBufferResource(backIndex);
        barrier.Transition.pResource = backBuffer ? backBuffer->Get() : nullptr;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        cmdList->ResourceBarrier(1, &barrier);
    }

    bool RenderEngine::CompositeSoftwareReflections(CommandList* cmdList,
                                                UINT backIndex,
                                                D3D12_GPU_VIRTUAL_ADDRESS lightCbGpu)
    {
        if (!cmdList || lightCbGpu == 0) {
            return true;
        }
        // Nothing traced into the reflection texture when this frame's policy was built (async
        // BVH build still running): adding it would composite undefined data, or double the
        // specular of a frame lit with reflectionMode 0.
        if (!m_renderTargetPool.GetSWRTReflectionTexture().IsValid() ||
            !m_swrtReflectionReadable ||
            !m_renderTargetPool.GetGBufferAlbedo().IsValid() ||
            !m_renderTargetPool.GetGBufferNormal().IsValid() ||
            !m_renderTargetPool.GetGBufferMaterial().IsValid()) {
            return true;
        }

        cmdList->SetGraphicsRootSignature(m_pipelineStateCache.GetRootSignature());
        cmdList->SetPipelineState(m_pipelineStateCache.GetSwrtReflectionCompositePipelineState());
        cmdList->RSSetViewports(1, &m_viewport);
        cmdList->RSSetScissorRects(1, &m_scissorRect);

        auto rtv = m_renderTargetPool.GetSceneColorRtv();
        cmdList->OMSetRenderTargets(1, &rtv, FALSE, nullptr);

        DescriptorHeap* heaps[] = { m_srvAllocator.GetHeap() };
        cmdList->SetDescriptorHeaps(1, heaps);
        cmdList->SetGraphicsRootDescriptorTable(0, m_renderTargetPool.GetGBufferAlbedoSrv());
        cmdList->SetGraphicsRootConstantBufferView(3, lightCbGpu);
        cmdList->SetGraphicsRootDescriptorTable(6, m_renderTargetPool.GetGBufferMaterialSrv());
        cmdList->SetGraphicsRootDescriptorTable(7, m_renderTargetPool.GetSWRTReflectionSrv());
        cmdList->SetGraphicsRootDescriptorTable(8, m_renderTargetPool.GetGBufferNormalSrv());
        cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        // CommandList::DrawInstanced (GraphicsDevice.h) is an uninstrumented pass-through, so
        // every raw draw has to bump the debug counter itself or RenderGraph's [DrawRange] log
        // silently reports this pass as having drawn nothing. SSAO, FXAA and the SSR composite
        // already do this; these two were missed, which made the tone map pass look dead in the
        // log while it was in fact drawing every frame.
#if defined(_DEBUG)
        DebugIncrementDrawCount();
#endif
        cmdList->DrawInstanced(3u, 1u, 0u, 0u);

        return true;
    }

    bool RenderEngine::ToneMapSceneColor(CommandList* cmdList, UINT backIndex)
    {
        if (!cmdList ||
            !m_renderTargetPool.GetSceneColorTexture().IsValid()) {
            return false;
        }

        // SceneColor's resource state is owned by the RenderGraph, not by this function.
        // PostProcessRenderPass::Setup declares Read("SceneColor"), and RenderGraph::Execute
        // already transitions every declared read to PIXEL_SHADER_RESOURCE before invoking
        // the pass -- so the texture is ALREADY in that state when we get here.
        //
        // This used to emit its own RENDER_TARGET -> PIXEL_SHADER_RESOURCE barrier plus a
        // matching restore, duplicating the graph's transition with a hardcoded StateBefore.
        // Because the graph had already moved the resource, that StateBefore was wrong and
        // D3D12 rejected the barrier ("Before state (RENDER_TARGET) ... does not match ...
        // PIXEL_SHADER_RESOURCE"); the restore then left the resource in RENDER_TARGET while
        // the graph's tracker still believed it was PIXEL_SHADER_RESOURCE, so the error also
        // appeared in the opposite direction on the following frame. A rejected barrier means
        // SceneColor could be sampled while still bound as a render target, which is what made
        // the whole frame come out black -- and why enabling any extra pass that writes
        // SceneColor (particles, the GI probe debug view) changed the result: it changed which
        // pass touched SceneColor last, so the states sometimes happened to line up.
        //
        // Do not reintroduce a manual barrier here. If a different state is needed, express it
        // through the pass's Setup() declarations so the graph stays the single owner.

        // Temporal upscaler (BeginTemporalUpscaleFrame decided whether it runs): SceneColor, depth
        // (read by PostProcessRenderPass while active) and the motion vectors are all in
        // PIXEL_SHADER_RESOURCE here, and the SDK returns them to it. It binds its own heaps and root
        // signature, which the code below sets again. On success the tone map samples its output-size
        // result instead of SceneColor; on failure it falls back to the bilinear upsample.
        GpuDescriptorHandle toneMapInput = m_renderTargetPool.GetSceneColorSrv();
        if (m_temporalUpscalerActive && m_temporalUpscaler && m_passes.motionVectorRenderPass &&
            m_passes.motionVectorRenderPass->IsActive()) {
            TemporalUpscalerDispatch inputs;
            inputs.cmdList = cmdList->Get();
            inputs.color = m_renderTargetPool.GetSceneColorTexture().Get();
            inputs.depth = m_renderTargetPool.GetDepth().Get();
            inputs.motionVectors = m_passes.motionVectorRenderPass->GetTexture();
            inputs.renderWidth = static_cast<UINT>(m_viewport.Width);
            inputs.renderHeight = static_cast<UINT>(m_viewport.Height);
            inputs.jitterPixels[0] = m_jitterPixels[0];
            inputs.jitterPixels[1] = m_jitterPixels[1];
            inputs.frameTimeMs = m_deltaTime * 1000.0f;
            inputs.nearClip = m_cameraState.GetNearClip();
            inputs.farClip = m_cameraState.GetFarClip();
            inputs.fovY = 2.0f * std::atan(m_cameraState.GetTanHalfFovY());
            inputs.reset = m_temporalUpscalerReset;
            if (m_temporalUpscaler->Record(inputs)) {
                toneMapInput = m_temporalUpscaler->GetOutputSrv();
            }
        }

        cmdList->SetGraphicsRootSignature(m_pipelineStateCache.GetRootSignature());
        DescriptorHeap* heaps[] = { m_srvAllocator.GetHeap() };
        cmdList->SetDescriptorHeaps(1, heaps);

        // Bloom reads SceneColor in the PIXEL_SHADER_RESOURCE state the graph left it in and
        // only transitions its own private mips (BloomRenderer). It changes the PSO, viewport and
        // render target, all of which are set again below.
        auto* frame = m_frameCoordinator.GetFrameContext(backIndex);
        bool bloomActive = false;
        if (m_settings.bloomEnabled && frame && m_bloomRenderer.IsReady()) {
            bloomActive = m_bloomRenderer.Execute(*cmdList, m_renderTargetPool.GetSceneColorSrv(),
                                                  m_pipelineStateCache, frame->constants,
                                                  m_settings.bloomRadius);
        }

        // Auto exposure: read this back-buffer slot's meter from FRAME_SLOTS frames ago (BeginFrame
        // waited for its fence), then meter the current SceneColor into the same slot. Like bloom it
        // only reads SceneColor in PIXEL_SHADER_RESOURCE and changes PSO / viewport / RTV, set below.
        if (m_settings.autoExposure) {
            m_autoExposure.ReadAndAdapt(backIndex, m_settings.autoExposureSettings);
            if (frame && m_autoExposure.IsReady()) {
                m_autoExposure.Record(*cmdList, m_renderTargetPool.GetSceneColorSrv(), m_pipelineStateCache,
                                      frame->constants, backIndex);
            }
        }

        // The HDR10 PSO only differs in RTVFormats[0] (DXGI_FORMAT_R10G10B10A2_UNORM instead of
        // R8G8B8A8_UNORM), matching whichever format the swap chain is actually running -- see
        // m_hdrOutputActive / Renderer::ResizeViewport.
        cmdList->SetPipelineState(m_hdrOutputActive ? m_pipelineStateCache.GetToneMapHdr10PipelineState()
                                                     : m_pipelineStateCache.GetToneMapPipelineState());
        // Output size: ToneMap_PS samples SceneColor by UV with LinearWrap, so a render scale below 1
        // is upsampled bilinearly here unless the temporal upscaler above already made it output size.
        cmdList->RSSetViewports(1, &m_outputViewport);
        cmdList->RSSetScissorRects(1, &m_outputScissorRect);

        auto rtv = m_renderTargetPool.GetBackBufferRtv(backIndex);
        cmdList->OMSetRenderTargets(1, &rtv, FALSE, nullptr);

        cmdList->SetGraphicsRootDescriptorTable(0, toneMapInput);
        // t1 (root 1, the shadow-map table in the scene passes) carries the bloom result. While
        // bloom is off it gets SceneColor again, so the table is never left unbound, and
        // u_toneMapParams.w = 0 makes ToneMap_PS skip it.
        cmdList->SetGraphicsRootDescriptorTable(1, bloomActive ? m_bloomRenderer.GetResultSrv()
                                                               : m_renderTargetPool.GetSceneColorSrv());

        // ToneMapCB (b0, root parameter 2) has to be bound here. Without it the pass inherits
        // whatever CBV the previous draw left in that slot -- a plain 128-byte camera CB -- and
        // ToneMap_PS reads u_toneMapParams from offset 128, i.e. past the end of it. The exposure
        // it got was therefore garbage rather than RenderSettings::exposure, which is why the
        // slider had no effect and why the tone mapper crushed the image: the debug G-Buffer views
        // write large enough values to survive it, but the actual lit scene is small HDR values
        // and collapsed to black.
        //
        // The camera CB layout already reserves extra0 at exactly offset 128 (mvp 64B + world 64B),
        // which is the slot ToneMapCB declares u_toneMapParams in, so no new buffer type is needed.
        // mvp/world are padding for this pass, except mvp[0], which carries the bloom scale.
        if (frame) {
            const float unusedMatrix[16] = {};
            // First matrix slot doubles as u_bloomScale (ToneMap_PS): [0] = 1 / bloom mip count.
            // Rows 1..3 are u_colorGrade[3] (ASC CDL): slope + saturation, offset + enabled, power.
            float bloomScaleMatrix[16] = {};
            bloomScaleMatrix[0] = bloomActive ? m_bloomRenderer.GetResultScale() : 0.0f;
            const ColorGradingSettings& grade = m_settings.colorGrading;
            for (int i = 0; i < 3; ++i) {
                bloomScaleMatrix[4 + i] = grade.slope[i];
                bloomScaleMatrix[8 + i] = grade.offset[i];
                bloomScaleMatrix[12 + i] = grade.power[i];
            }
            bloomScaleMatrix[7] = grade.saturation;
            bloomScaleMatrix[11] = grade.enabled ? 1.0f : 0.0f;
            // y: HDR10 output active this frame (see m_hdrOutputActive / Renderer::ResizeViewport),
            // z: HDR10 paper-white nits (RenderSettings::hdrPaperWhiteNits). Both ignored by
            // ToneMap_PS.hlsl's SDR path, which is unchanged.
            const float toneMapParams[4] = {
                GetEffectiveExposure(),
                m_hdrOutputActive ? 1.0f : 0.0f,
                m_settings.hdrPaperWhiteNits,
                bloomActive ? m_settings.bloomIntensity : 0.0f  // w: bloom lerp weight
            };
            const D3D12_GPU_VIRTUAL_ADDRESS toneMapCb =
                m_frameCoordinator.PushCameraCB(*frame, bloomScaleMatrix, unusedMatrix, toneMapParams,
                                                nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
            if (toneMapCb != 0) {
                cmdList->SetGraphicsRootConstantBufferView(2, toneMapCb);
            }
        }

        cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
#if defined(_DEBUG)
        DebugIncrementDrawCount();
#endif
        cmdList->DrawInstanced(3u, 1u, 0u, 0u);

        // No restore barrier: the graph transitions SceneColor back itself when a later pass
        // declares it as a write/color target, and it records the resource's final state at
        // frame end. Restoring here would desynchronise the graph's tracker again.
        return true;
    }

    bool RenderEngine::CopySceneColorForTransmission(CommandList* cmdList)
    {
        if (!cmdList) {
            return true;
        }
        if (!m_renderTargetPool.GetSceneColorTexture().IsValid() ||
            !m_renderTargetPool.GetTransmissionSceneColorCopyTexture().IsValid()) {
            return false;
        }

        Resource& sceneColor = m_renderTargetPool.GetSceneColorTexture();
        Resource& transmissionCopy = m_renderTargetPool.GetTransmissionSceneColorCopyTexture();

        // No barriers here. TransparentSceneColorCopyRenderPass::Setup declares SceneColor as a
        // copy source and TransmissionSceneColor as a copy destination, so the graph has already
        // put both in the states this copy needs and its tracker still matches the hardware.
        // Issuing barriers from inside a pass is what desynchronised the tracker before, and the
        // debug layer caught it as a before-state mismatch on every launch.
        cmdList->Get()->CopyResource(transmissionCopy.Get(), sceneColor.Get());
        return true;
    }

    void RenderEngine::CaptureSceneColorHistory(CommandList* cmdList, UINT backIndex)
    {
        if (!cmdList || !m_device ||
            m_settings.renderPathMode != RenderPathMode::Raster ||
            !m_settings.rasterScreenSpaceReflectionEnabled ||
            m_outputWidth == 0u || m_outputHeight == 0u) {
            return;
        }

        // The copy source is the back buffer, so the history has the output size, not the render size.
        const auto* backBuffer = m_renderTargetPool.GetBackBufferResource(backIndex);
        const uint32_t width = m_outputWidth;
        const uint32_t height = m_outputHeight;
        if (!backBuffer || !backBuffer->IsValid() ||
            !m_renderTargetPool.EnsureTransparentSceneColorCopy(*m_device, width, height)) {
            m_sceneColorHistoryValid = false;
            return;
        }

        Resource& history = m_renderTargetPool.GetTransparentSceneColorCopyTexture();
        if (!history.IsValid()) {
            m_sceneColorHistoryValid = false;
            return;
        }

        D3D12_RESOURCE_BARRIER preCopy[] = {
            CD3DX12_RESOURCE_BARRIER::Transition(backBuffer->Get(),
                                                 D3D12_RESOURCE_STATE_PRESENT,
                                                 D3D12_RESOURCE_STATE_COPY_SOURCE),
            // 0xC0, not 0x80: this texture is created through the RHI as
            // RhiResourceState::ShaderResource (RenderTargetPoolSwrt.cpp), which D3D12 realises as
            // NON_PIXEL|PIXEL. The resource trace confirms initialState=0xC0, so claiming PIXEL
            // alone here described a state it had never been in.
            CD3DX12_RESOURCE_BARRIER::Transition(history.Get(),
                                                 kHistoryReadState,
                                                 D3D12_RESOURCE_STATE_COPY_DEST)
        };
        cmdList->ResourceBarrier(_countof(preCopy), preCopy);
        cmdList->Get()->CopyResource(history.Get(), backBuffer->Get());

        D3D12_RESOURCE_BARRIER postCopy[] = {
            CD3DX12_RESOURCE_BARRIER::Transition(backBuffer->Get(),
                                                 D3D12_RESOURCE_STATE_COPY_SOURCE,
                                                 D3D12_RESOURCE_STATE_PRESENT),
            CD3DX12_RESOURCE_BARRIER::Transition(history.Get(),
                                                 D3D12_RESOURCE_STATE_COPY_DEST,
                                                 kHistoryReadState)
        };
        cmdList->ResourceBarrier(_countof(postCopy), postCopy);
        m_sceneColorHistoryValid = true;
    }

    void RenderEngine::SubmitAndPresent(CommandList* cmdList, UINT frameIndex)
    {
        // Single choke point for every present path (main frame graph, the two graph-failure
        // fallbacks, and RenderBootFrame), so a queued screenshot is honoured no matter which
        // path built the frame. The copy has to go in while the command list is still open;
        // the PNG can only be written after the GPU has run it.
        RecordPendingScreenshotCopy(cmdList, frameIndex);

        // ResolveQueryData has to be recorded while the command list is still open, and on
        // the same list that carried the queries. Sharing the present choke point means the
        // fallback and boot paths -- which open a frame but register no timed passes -- also
        // close their profiler frame cleanly (scopeCount 0 skips the resolve entirely).
        if (cmdList) {
            m_gpuTimestampProfiler.EndFrame(cmdList->Get());
        }

        Profiler::ScopedCpuEvent presentEvent("SubmitAndPresent");
        if (m_device &&
            RenderFrameOrchestrator::SubmitAndPresent(*m_device, m_frameCoordinator, cmdList, frameIndex)) {
            RetireDeferredUploadBatches();
        }

        ResolvePendingScreenshot();
    }


} // namespace SasamiEngine::Renderer
