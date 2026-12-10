// RendererFrameGraph.cpp
// Renderer::Render -- the per-frame sequence itself, and nothing else. Its single
// responsibility is deciding what happens in what order: open the frame, run each stage,
// register the passes, execute the graph, and close the frame by presenting.
//
// Everything a stage *does* lives elsewhere, one responsibility per file, because each of
// those is a decision made from its own inputs rather than from the frame's ordering:
//   - RendererNativeFrame.cpp        the whole non-DX12 frame (never touches this graph)
//   - RendererCameraBudget.cpp       sizing the frame's per-draw camera constant buffer
//   - RendererFrameTargets.cpp       ensuring and importing this frame's render targets
//   - RendererPostProcessPasses.cpp  configuring the screen-space post-process passes
//   - RendererDrawCallbacks.cpp      stage 4: the draw/shadow-draw callbacks
//   - RendererPassServices.cpp       stage 5: pass inputs, services and the execute context
//   - RendererComputeQueue.cpp       the cross-queue compute fence, wait and signal
//   - RendererGI.cpp                 advancing a requested GI probe bake by one frame (GlobalIlluminationSystem)
//   - RendererGraphicsCommands.cpp   the individual recorded command sequences
//
// What stays here is only what the ordering itself owns: the back-buffer index and the
// frame context, the GPU-profiler frame ring (whose correctness is a statement about order
// relative to BeginFrame), the graph's Clear/Execute/Clear lifecycle, the two
// pass-registration failure paths that still have to present something, and the frame-tail
// simulation steps that are deliberately after the graph read their state.
#include "d3dx12.h"
#include "Renderer/Runtime/RendererPasses.h"

#include <cstdio>
#include "Renderer/Scene/SceneSynchronizer.h"
#include "Renderer/Scene/EnvironmentManager.h"
#include "Renderer/Fluid/GpuIsoSurfaceExtractor.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include <windows.h>
#include <windowsx.h>

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

import Sasami.Common;
#include "Renderer/Utilities/ResourceUploadUtility.h"
#include "Renderer/Runtime/FrameRenderContext.h"

using namespace std;


namespace SasamiEngine::inline Renderer::Runtime
{
    void RenderEngine::Render(const OverlayRenderCallback& overlay)
    {
        Profiler::ScopedCpuEvent frameEvent("Renderer::Render");

        if (!m_device) {
            return;
        }
        ++m_renderCallCounter;

        // The D3D12 and native paths consume the camera differently -- one bakes an MVP per
        // object, the other hands the backend a view-projection -- so when the two backends
        // disagree about where the camera is standing, this is the first thing to compare.
        // Logged only when it changes, which for a parked camera means once.
        {
            const float* pv = m_cameraState.GetPV();
            char signature[128];
            snprintf(signature,
                     sizeof(signature),
                     "%.3f %.3f %.3f %.3f %.3f %.3f",
                     pv[0], pv[5], pv[10], pv[12], pv[13], pv[14]);
            if (m_lastLoggedCameraSignature != signature) {
                m_lastLoggedCameraSignature = signature;
                char message[224];
                snprintf(message,
                         sizeof(message),
                         "Renderer::Render: viewProjection diag/translation row = %s\n",
                         signature);
                DebugLog(message);
            }
        }

        // The whole non-DX12 frame is handled in RendererNativeFrame.cpp (see Renderer.h for why
        // it lives in a separate file). A true return means that path fully executed the frame.
        if (RenderNativeBackendFrame(overlay)) {
            return;
        }

        RetireFrameEnvironmentUploads();
        RetireDeferredUploadBatches();
        // RP-1: restores the render size after a reflection probe capture, or swaps in the face camera.
        BeginReflectionProbeFrame();
        // Render scale, jitter, mip bias and motion vectors; after the probe so its face camera / size win.
        BeginTemporalUpscaleFrame();

        if (m_deltaTime > 0.0f) {
            m_sceneTime += m_deltaTime;
        }

        // A few ms of the cluster build per frame after a geometry change (the policy keeps the
        // cluster path off until it is ready); nothing is built while the cluster path is unusable.
        if (IsClusterPathAvailable()) {
            constexpr double CLUSTER_BUILD_BUDGET_MS = 4.0;
            m_sceneSubmitter.StepClusterDagGpuBuild(CLUSTER_BUILD_BUDGET_MS);
        }

        const UINT backIndex = m_device->GetSwapChain()->GetCurrentBackBufferIndex();
        auto* frame = m_frameCoordinator.GetFrameContext(backIndex);
        if (!frame) {
            return;
        }

        CommandList* cmdList = nullptr;
        if (!m_frameCoordinator.BeginFrame(backIndex, cmdList)) {
            return;
        }

        // BeginFrame above waited on the fence for this back-buffer slot, i.e. the GPU has
        // finished frame (counter - GetBackBufferCount()). kFrameLatency is >= that, so the
        // frame we read here finished even earlier and its readback memory is settled.
        //
        // Order matters: kFrameLatency == the ring size, so (counter - kFrameLatency) maps to
        // the very slot BeginFrame is about to reuse. Reading it after would return this
        // frame's uninitialized metadata instead of the completed frame's results.
        // Increment first: the counter must already name the frame about to be recorded, because
        // the slot BeginFrame is about to claim is exactly the one holding frame
        // (thisFrame - kFrameLatency). Reading before the increment asks for one frame further
        // back than the ring actually still holds, and UpdateResults' appFrameIndex guard
        // (correctly) rejects every such request, leaving the results permanently empty.
        ++m_gpuProfilerFrameCounter;
        if (m_gpuProfilerFrameCounter >= GpuTimestampProfiler::kFrameLatency) {
            m_gpuTimestampProfiler.UpdateResults(
                m_gpuProfilerFrameCounter - GpuTimestampProfiler::kFrameLatency);
        }
        m_gpuTimestampProfiler.BeginFrame(m_gpuProfilerFrameCounter);
        // todo005: dynamic vertex rings in gpuCopy mode wrote this frame's vertices into staging buffers
        // (app update, before Render); copy them into the GpuOnly copies before any pass draws them.
        {
            D3D12CommandListRhiEncoder copyEncoder(*m_device, *cmdList);
            m_meshBuffer.RecordDynamicVertexCopies(copyEncoder);
            if (m_passes.oceanSurfaceRenderPass) {
                m_passes.oceanSurfaceRenderPass->RecordVertexCopies(copyEncoder);
            }
            if (m_passes.foamSpriteRenderPass) {
                m_passes.foamSpriteRenderPass->RecordVertexCopies(copyEncoder);
            }
        }
        EnsureFrameCameraConstantBuffers(*frame);

        const bool atmosphereSky = m_skybox.GetAtmosphereSky().enabled;
        if (atmosphereSky) {
            m_gpuTimestampProfiler.BeginScope(cmdList->Get(), "AtmosphereSky");
        }
        UpdateAerialPerspectiveCamera();
        m_environmentManager->EnsureTexturesUploaded(cmdList, m_frameEnvironmentUploads);
        if (atmosphereSky) {
            m_gpuTimestampProfiler.EndScope(cmdList->Get());
        }
        if (m_passes.aerialPerspectiveRenderPass) {
            m_passes.aerialPerspectiveRenderPass->SetVolume(
                m_skybox.IsAerialPerspectiveReady() ? m_skybox.GetAerialPerspectiveSrv() : GpuDescriptorHandle{});
        }

        FrameRenderContext frameContext;
        frameContext.cmdList   = &cmdList;
        frameContext.frame     = frame;
        frameContext.backIndex = backIndex;
        // View framework V3-2a: the per-view half of the frame (targets, callbacks, graph,
        // scene-colour history) is RecordFrameView; what follows runs once per frame whatever the
        // number of views. One view is recorded today, so the frame is the same as before the split.
        // The cluster path's page-pool residency, upload ring and offset table are per frame, not
        // per view (V3-2b-2): the first view opens it (RecordFrameView) and it is closed here once
        // every view has run, also when a view's graph failed: views that reported streaming
        // feedback still decide the next frame's resident set, and skipping the close would stall
        // streaming for as long as one pass keeps failing.
        m_clusterFrameUpdateOpen = false;
        const FrameViewResult viewResult = RecordFrameView(frameContext);
        if (m_clusterFrameUpdateOpen) {
            EndClusterFrameUpdate();
            m_clusterFrameUpdateOpen = false;
        }
        if (viewResult == FrameViewResult::Aborted) {
            return;
        }
        if (viewResult == FrameViewResult::GraphFailed) {
            PresentFrameWithoutScene(overlay, cmdList, backIndex);
            return;
        }
        EndReflectionProbeFrame(cmdList);
        StepFrameTailSimulations(frameContext);
        PresentFrame(overlay, cmdList, backIndex);
    }


    RenderEngine::FrameViewResult RenderEngine::RecordFrameView(FrameRenderContext& frameContext)
    {
        CommandList*& cmdList = *frameContext.cmdList;
        const UINT backIndex = frameContext.backIndex;
        // Each view writes its own light CB slot (camera, cascades), see LightSystem::FrameResources.
        frameContext.frame->light.viewSlot = (std::min)(m_frameViewIndex, LightSystem::FrameResources::MAX_VIEWS - 1u);
        // GPU timer scopes of a second view get a "V<n>." prefix; the first view keeps the old names.
        m_gpuTimestampProfiler.SetScopePrefix(m_frameViewIndex == 0u ? std::string() : "V" + std::to_string(m_frameViewIndex) + ".");

        m_renderGraph.Clear();
        if (!EnsureAndImportFrameTargets(backIndex)) {
            return FrameViewResult::Aborted;
        }
        ConfigurePostProcessPasses(backIndex);

        // Stages 4-5 (draw-callback construction and render-pass input/service construction)
        // used to be inlined here; they now live in RendererDrawCallbacks.cpp and
        // RendererPassServices.cpp. FrameRenderContext carries the state they build (and
        // that this function and stages 6-9 below still need) safely across that split --
        // see FrameRenderContext.h.
        PrepareFrameDrawCallbacks(frameContext);
        BuildFramePassInputsAndServices(frameContext);
        // Opened by the first view only, after its targets exist (an aborted view must not leave
        // page copies on a command list that is never submitted) and before any pass reads the
        // page pool (the shadow cascades come first).
        if (!m_clusterFrameUpdateOpen) {
            BeginClusterFrameUpdate(cmdList, backIndex, frameContext.executionPolicy.useMeshShader);
            m_clusterFrameUpdateOpen = true;
        }
        // Only computeCmdList/computeSlot are still read below (stage 7's compute-queue
        // submit); executionPolicy/frameInputs/executionServices etc. are consumed entirely
        // within stage 5 (BuildFramePassInputsAndServices) and RenderGraph::Execute(), which
        // reads them via frameContext.executeContext, not through a bare local here.
        CommandList* const computeCmdList = frameContext.computeCmdList;
        const UINT computeSlot = frameContext.computeSlot;

        if (!m_passRegistry.RegisterPassesToRenderGraph(m_renderGraph, frameContext.executeContext, m_settings.renderPathMode, m_passes.rayTracingRenderPass)) {
            m_renderGraph.Clear();
            return FrameViewResult::GraphFailed;
        }

        m_passRegistry.RegisterPhaseCompletionNodesToRenderGraph(m_renderGraph, frameContext.executeContext);

        const bool graphExecuted = m_renderGraph.Execute();
        m_renderGraph.Clear();
        SubmitFrameComputeCommands(computeCmdList, computeSlot);

        if (!graphExecuted) {
            return FrameViewResult::GraphFailed;
        }

        CaptureSceneColorHistory(cmdList, backIndex);
        return FrameViewResult::Recorded;
    }

    void RenderEngine::StepFrameTailSimulations(FrameRenderContext& frameContext)
    {
        CommandList* const cmdList = *frameContext.cmdList;

        // Advance the fluid heightfield simulation after the render graph has read this
        // frame's state (FluidSurface_VS samples GetCurrentHeightGpuVA/GetUpdateCBGpuVA);
        // the updated buffer becomes visible starting next frame (1-frame lag), mirroring
        // the GI probe update timing below.
        m_dynamicWind.Advance(m_deltaTime);
        if (m_readyState.IsFeatureReady(m_readyState.fluidReady) && m_fluidSim.IsInitialized() && cmdList) {
            float ambientWind[3];
            m_smokeSim.GetWindVelocity(ambientWind);
            m_fluidSim.SetWind(m_dynamicWind, ambientWind);
            m_fluidSim.Update(m_deltaTime, *m_device, *cmdList);
            // FG-1: the fog pass read the sheet earlier in this frame; the new state shows next frame.
            if (m_waterFogSheet.GetSettings().enabled) {
                m_waterFogSheet.SetWind(m_dynamicWind, ambientWind);
                m_waterFogSheet.SetVoxelWindField(m_voxelWind);
                m_gpuTimestampProfiler.BeginScope(cmdList->Get(), "WaterFogSheet");
                m_waterFogSheet.Update(m_deltaTime, *cmdList, m_fluidSim);
                m_gpuTimestampProfiler.EndScope(cmdList->Get());
            }
        }
        // FG-2: the fog pass read the haze earlier in this frame; the new state shows next frame.
        if (m_windHaze.GetSettings().enabled && cmdList) {
            float ambientWind[3];
            m_smokeSim.GetWindVelocity(ambientWind);
            m_windHaze.SetWind(m_dynamicWind, ambientWind);
            m_windHaze.SetVoxelWindField(m_voxelWind);
            m_gpuTimestampProfiler.BeginScope(cmdList->Get(), "WindHaze");
            m_windHaze.Update(m_deltaTime, *cmdList, m_cameraState.GetPos());
            m_gpuTimestampProfiler.EndScope(cmdList->Get());
        }
        // Same one-frame lag as the heightfield: the raymarch pass read this frame's state earlier
        // in the graph, so stepping here makes the result visible next frame.
        m_smokeSim.SetLocalWindSources(m_dynamicWind);
        m_smokeSim.SetVoxelWindField(m_voxelWind);
        if (m_readyState.IsFeatureReady(m_readyState.smokeReady) && m_smokeSim.IsInitialized() && cmdList) {
            const bool smokeUpdated = m_smokeSim.Update(*cmdList, m_deltaTime);
            // Reads the state buffer Update just left in NON_PIXEL_SHADER_RESOURCE, on the same command list.
            if (smokeUpdated && m_smokeSurfaceGpu && m_smokeSurfaceGpu->IsEnabled() && frameContext.graphicsCommandEncoder) {
                Fluid::GpuIsoSurfaceInputs inputs;
                inputs.densityState = m_smokeSim.GetCurrentStateGpuVA();
                inputs.dims[0] = m_smokeSim.GetCountX();
                inputs.dims[1] = m_smokeSim.GetCountY();
                inputs.dims[2] = m_smokeSim.GetCountZ();
                inputs.origin[0] = m_smokeSim.GetOriginX();
                inputs.origin[1] = m_smokeSim.GetOriginY();
                inputs.origin[2] = m_smokeSim.GetOriginZ();
                inputs.cellSize = m_smokeSim.GetCellSize();
                std::string surfaceError;
                if (!m_smokeSurfaceGpu->Record(*frameContext.graphicsCommandEncoder, inputs, surfaceError)) {
                    static bool s_smokeSurfaceErrorLogged = false;
                    if (!s_smokeSurfaceErrorLogged) {
                        s_smokeSurfaceErrorLogged = true;
                        DebugLog(("Renderer: GpuIsoSurfaceExtractor::Record failed: " + surfaceError + "\n").c_str());
                    }
                }
            }
        }
        if (m_readyState.IsFeatureReady(m_readyState.particlesReady) && m_particleSystem.IsInitialized() && frameContext.graphicsCommandEncoder) m_particleSystem.Update(m_deltaTime, *frameContext.graphicsCommandEncoder);
        if (GetCrowdEnabled() && m_crowdSystem.IsInitialized()) {
            std::string crowdError;
            if (!m_crowdSystem.Update(m_deltaTime, crowdError)) {
                static bool s_crowdUpdateErrorLogged = false;
                if (!s_crowdUpdateErrorLogged) {
                    s_crowdUpdateErrorLogged = true;
                    DebugLog(("Renderer: CrowdSystem::Update failed: " + crowdError + "\n").c_str());
                }
            }
        }

        for (const FrameComputeHook& hook : m_frameComputeHooks) {
            if (hook && frameContext.graphicsCommandEncoder) {
                hook(*frameContext.graphicsCommandEncoder);
            }
        }

        StepGIBake(cmdList);
        StepSurfaceCacheBvh(cmdList);
    }

    void RenderEngine::PresentFrameWithoutScene(const OverlayRenderCallback& overlay, CommandList* cmdList, UINT backIndex)
    {
        if (overlay) {
            TransitionBackBufferToRenderTarget(cmdList, backIndex);
            ClearAndBindMainTargets(cmdList, backIndex);
            overlay(*cmdList, m_renderTargetPool.GetSwapChainBufferRtv(backIndex));
            TransitionBackBufferToPresent(cmdList, backIndex);
        }
        SubmitAndPresent(cmdList, backIndex);
    }

    void RenderEngine::PresentFrame(const OverlayRenderCallback& overlay, CommandList* cmdList, UINT backIndex)
    {
        // View framework V2: the passes above finished in the view texture (the pool's back buffer
        // override), which rests in PRESENT/COMMON. The UI samples it while drawing into the swap
        // chain buffer, which gets nothing else, so it is cleared to the editor background first.
        // With two slots (V3-1) the UI shows both, so both go to PIXEL_SHADER_RESOURCE.
        D3D12_RESOURCE_BARRIER viewToRead[2]{};
        D3D12_RESOURCE_BARRIER viewToRest[2]{};
        UINT viewBarrierCount = 0;
        for (UINT i = 0; m_viewOutputEnabled && i < m_viewOutputSlots; ++i) {
            if (!m_viewOutputs[i].IsValid()) {
                continue;
            }
            viewToRead[viewBarrierCount] = CD3DX12_RESOURCE_BARRIER::Transition(
                m_viewOutputs[i].Get(), D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            viewToRest[viewBarrierCount] = CD3DX12_RESOURCE_BARRIER::Transition(
                m_viewOutputs[i].Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_PRESENT);
            ++viewBarrierCount;
        }
        const bool viewOutput = viewBarrierCount > 0;
        if (viewOutput) {
            cmdList->ResourceBarrier(viewBarrierCount, viewToRead);
        }
        if (overlay) {
            TransitionBackBufferToRenderTarget(cmdList, backIndex);
            if (viewOutput) {
                ClearAndBindMainTargets(cmdList, backIndex);
            } else {
                BindMainTargets(cmdList, backIndex);
            }
            overlay(*cmdList, m_renderTargetPool.GetSwapChainBufferRtv(backIndex));
            TransitionBackBufferToPresent(cmdList, backIndex);
        }
        if (viewOutput) {
            cmdList->ResourceBarrier(viewBarrierCount, viewToRest);
        }
        SubmitAndPresent(cmdList, backIndex);
    }

} // namespace SasamiEngine::Renderer
