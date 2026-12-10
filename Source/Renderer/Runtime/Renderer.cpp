#include "Renderer/Fog/FroxelFogVolume.h"
#include "Renderer/Runtime/NativeBackendFrame.h"
#include "Renderer/Runtime/RendererPasses.h"
#include "Renderer/Passes/Debug/DebugProbeGridRenderPass.h"
#include "Renderer/Fluid/GpuIsoSurfaceExtractor.h"
#include "Renderer/SurfaceCache/GpuSurfaceCacheSunLighter.h"
#include "Renderer/SurfaceCache/SurfaceCacheScene.h"
#include "Renderer/Scene/SceneSynchronizer.h"
#include "Renderer/Scene/EnvironmentManager.h"

#include <algorithm>
#include <iterator>
#include <array>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <string>
#include <system_error>
#include <unordered_map>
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
#include "Renderer/Passes/Core/RenderPassSetupContext.h"
#include "d3dx12.h"

using namespace std;

namespace SasamiEngine::inline Renderer::Runtime
{
    using Math::Mul4x4;

    namespace
    {
        // ToCompatibilityDx12State / ToCompatibilityDx12Topology / D3D12CommandListRhiEncoder
        // used to be defined here as well. They now live in D3D12CommandListRhiEncoder.h with
        // external linkage so RendererDrawCallbacks.cpp and RendererPassServices.cpp can share
        // one definition; this file reaches them through Renderer.h -> FrameRenderContext.h.
        uint32_t ComputeScaledDimension(uint32_t dimension, float scale)
        {
            return std::max(1u, static_cast<uint32_t>(std::round(static_cast<float>(dimension) * scale)));
        }

        bool UsesRuntimeAmbientOcclusionMode(RendererEnums::AmbientOcclusionMode mode)
        {
            return mode == RendererEnums::AmbientOcclusionMode::RuntimeAOOnly ||
                   mode == RendererEnums::AmbientOcclusionMode::RayTracedAOOnly ||
                   mode == RendererEnums::AmbientOcclusionMode::Hybrid;
        }

        bool UsesRayTracedRuntimeAmbientOcclusion(RendererEnums::AmbientOcclusionMode mode,
                                                  RendererEnums::RuntimeAmbientOcclusionMethod method)
        {
            return mode != RendererEnums::AmbientOcclusionMode::MaterialOnly &&
                   (method == RendererEnums::RuntimeAmbientOcclusionMethod::RayTraced ||
                    mode == RendererEnums::AmbientOcclusionMode::RayTracedAOOnly);
        }

        bool UsesSsaoRuntimeAmbientOcclusion(RendererEnums::AmbientOcclusionMode mode,
                                             RendererEnums::RuntimeAmbientOcclusionMethod method)
        {
            return UsesRuntimeAmbientOcclusionMode(mode) &&
                   !UsesRayTracedRuntimeAmbientOcclusion(mode, method);
        }

        bool UsesReflectionDebugView(RendererEnums::GBufferDebugView view)
        {
            return view == RendererEnums::GBufferDebugView::ReflectionRadiance ||
                   view == RendererEnums::GBufferDebugView::ReflectionAlpha ||
                   view == RendererEnums::GBufferDebugView::SwrtReflectionHitDistance ||
                   view == RendererEnums::GBufferDebugView::SwrtReflectionComposite;
        }


    }

    void RenderEngine::RetireDeferredUploadBatches()
    {
        if (m_deferredUploadBatches.empty()) {
            return;
        }

        const auto newEnd = std::remove_if(m_deferredUploadBatches.begin(),
                                           m_deferredUploadBatches.end(),
                                           [this](const DeferredUploadBatch& batch) {
                                               return m_frameCoordinator.IsFenceComplete(batch.retireFenceValue);
                                           });
        m_deferredUploadBatches.erase(newEnd, m_deferredUploadBatches.end());
    }

    void RenderEngine::RetireFrameEnvironmentUploads()
    {
        if (m_frameEnvironmentUploads.empty()) {
            return;
        }
        // Called at the start of the next Render(): the list that recorded the copies has been
        // executed (or dropped unexecuted) by now, so a fence signalled here follows it on the queue.
        DeferredUploadBatch batch;
        batch.uploadResources = std::move(m_frameEnvironmentUploads);
        m_frameEnvironmentUploads.clear();
        batch.retireFenceValue = m_frameCoordinator.SignalQueueFence();
        if (batch.retireFenceValue == 0) {
            m_device->WaitForGPU();
            return;
        }
        m_deferredUploadBatches.push_back(std::move(batch));
    }

    // EnsureEnvironmentTexturesUploaded and BuildSwrtFrameContext
    // are now implemented in EnvironmentManager and SceneSynchronizer respectively.

    bool RenderEngine::IsClusterPathAvailable()
    {
        // render.vgraster cpu|compute only need ClusterVertexRaster, so they also run without mesh shaders.
        return m_settings.useMeshShader &&
            (m_settings.clusterRasterMode != 0u
                 ? m_clusterVertexRaster.IsValid()
                 : m_pipelineStateCache.GetMeshShaderPipelineState().Get() != nullptr &&
                   m_pipelineStateCache.GetMeshShaderRootSignature().Get() != nullptr);
    }

    RenderPassExecutionPolicy RenderEngine::BuildRenderPassExecutionPolicy(bool useShadowTessPath)
    {
        const SWRTExecutor::PartialBehavior partialBehavior =
            m_rayTracing.Executor().ResolveBehavior(m_settings.rayTracingPerformancePreset);
        RenderPassExecutionPolicy policy{};
        policy.useTessellation = m_settings.useTessellation;
        policy.useTessellationWireframe = m_settings.tessWireframeEnabled;
        policy.useTessellationDebugColors = m_settings.tessDebugColorsEnabled;
        policy.clusterRasterMode = m_settings.clusterRasterMode;
        // Until the cluster build that Render steps each frame has finished, the VS path draws the
        // static items too (as with render.meshshader 0), so a scene load costs no single long frame.
        policy.useMeshShader = IsClusterPathAvailable() && m_sceneSubmitter.IsClusterDagGpuReady();
        policy.useShadowTessellationPath = useShadowTessPath;
        policy.useSoftwareRayTracedDirectionalShadow =
            (m_settings.renderPathMode == RenderPathMode::Raster) &&
            m_settings.rasterSoftwareRayTracedDirectionalShadowEnabled &&
            m_renderTargetPool.GetSWRTShadowTexture().IsValid();
        // Tells LightSystem::UpdateFrameLighting (via dirColor.w) whether the SWRT directional
        // shadow texture is trustworthy, so the pixel shader can fall back to fully lit instead of
        // sampling a never-traced texture. This is the pre-dispatch value; the SWRT shadow callback
        // refreshes it after this frame's trace, before ShadowRenderPass writes the light CB.
        m_lightSystem.SetDirectionalShadowSourceState(
            policy.useSoftwareRayTracedDirectionalShadow,
            policy.useSoftwareRayTracedDirectionalShadow && m_rayTracing.Executor().IsShadowCacheValid());
        policy.useSoftwareRayTracedReflections =
            (m_settings.renderPathMode == RenderPathMode::Raster) &&
            m_settings.rasterSoftwareRayTracedReflectionEnabled &&
            m_renderTargetPool.GetSWRTReflectionTexture().IsValid();
        const bool useScreenSpaceReflections =
            (m_settings.renderPathMode == RenderPathMode::Raster) &&
            !policy.useSoftwareRayTracedReflections &&
            m_settings.rasterScreenSpaceReflectionEnabled &&
            m_renderTargetPool.GetSSRSceneColorCopyTexture().IsValid() &&
            m_renderTargetPool.GetSSRReflectionTexture().IsValid();
        policy.useScreenSpaceReflections = useScreenSpaceReflections;
        // Like the shadow source state above: the lighting pass only reads the SWRT reflection
        // texture once a trace has written it. While the async BVH build is still running the
        // texture holds undefined data (created without initial data), so keep mode 0 (sky IBL).
        // CompositeSoftwareReflections reads the same snapshot: the trace of this frame runs between
        // here and the composite, so asking the executor again there would add the reflection to a
        // frame whose lighting still used the full sky IBL.
        m_swrtReflectionReadable =
            policy.useSoftwareRayTracedReflections && m_rayTracing.Executor().IsReflectionTextureWritten();
        policy.reflectionMode = m_swrtReflectionReadable ? 1.0f : 0.0f;
        // ReSTIR DI lighting: DeferredLighting replaces its point / spot loops with the pixel's
        // ReSTIR light (LightCB lightCounts[3] bit 8) only once the texture holds a result. Turning
        // the setting on therefore shades one frame with the plain loops before switching.
        m_swrtReSTIRLightingReadable =
            (m_settings.renderPathMode == RenderPathMode::Raster) &&
            m_settings.rasterSoftwareRayTracedReSTIRLightingEnabled &&
            m_renderTargetPool.GetReSTIRShadowTexture().IsValid() &&
            m_rayTracing.Executor().IsReSTIRLightingWritten();
        m_lightSystem.SetReSTIRPunctualLightingActive(m_swrtReSTIRLightingReadable);
        // ReSTIR GI: same rule, DeferredLighting swaps its indirect diffuse for t24 (bit 32).
        m_swrtReSTIRGIReadable =
            (m_settings.renderPathMode == RenderPathMode::Raster) &&
            m_settings.rasterSoftwareRayTracedReSTIRGIEnabled &&
            m_renderTargetPool.GetReSTIRGITexture().IsValid() &&
            m_rayTracing.Executor().IsReSTIRGIWritten();
        m_lightSystem.SetReSTIRGIActive(m_swrtReSTIRGIReadable);
        policy.ssrMaxDistance = m_settings.ssrMaxDistance;
        policy.ssrThickness = m_settings.ssrThickness;
        policy.ssrStepCount = m_settings.ssrStepCount;
        policy.ssrRoughnessCutoff = m_settings.ssrRoughnessCutoff;
        policy.ssrRefineSteps = m_settings.ssrRefineSteps;
        policy.ssrEdgeFade = m_settings.ssrEdgeFade;
        policy.ssrNormalOffset = m_settings.ssrNormalOffset;
        policy.ssrIntensity = m_settings.ssrIntensity;
        policy.ssrRoughnessBlur = m_settings.ssrRoughnessBlur;
        policy.softwareRayTracedShadowMapSize =
            policy.useSoftwareRayTracedDirectionalShadow
                ? partialBehavior.shadowMapSize
                : 4096u;
        policy.renderWidth = static_cast<uint32_t>(std::max(0.0f, m_viewport.Width));
        policy.renderHeight = static_cast<uint32_t>(std::max(0.0f, m_viewport.Height));
        policy.iblIntensity = m_settings.iblIntensity;
        policy.gBufferDebugView = m_settings.gBufferDebugView;
        policy.renderPathMode = m_settings.renderPathMode;
        policy.vsmBlurEnabled = m_settings.vsmBlurEnabled;
        m_lightSystem.SetAoMinOcclusion(m_settings.aoMinOcclusion);
        m_lightSystem.SetSkyAmbient(m_settings.skyAmbientIntensity, m_settings.skyAmbientSkyColor,
                                    m_settings.skyAmbientGroundColor, m_settings.skyAmbientSpecular,
                                    m_settings.skyAmbientProbeVisibility, m_settings.skyAmbientProbeVisibilityMin);
        m_lightSystem.SetAoDirectLightingStrength(m_settings.aoDirectLightingStrength);
        m_lightSystem.SetPunctualLightFalloff(m_settings.punctualLightFalloff);
        return policy;
    }

    RenderPassFrameInputs RenderEngine::BuildRenderPassFrameInputs(CommandList* cmdList,
                                                               IRhiCommandEncoder* commandEncoder,
                                                               RendererFrameCoordinator::FrameContext* frame,
                                                               D3D12_GPU_VIRTUAL_ADDRESS lightCbGpu,
                                                               GpuDescriptorHandle defaultAoSrv)
    {
        RenderPassFrameInputs inputs{};
        inputs.execution.cmdList = cmdList;
        inputs.execution.commandEncoder = commandEncoder;
        inputs.execution.pipelineStateCache = &m_pipelineStateCache;
        inputs.execution.srvHeap = m_srvAllocator.GetHeap();
        inputs.execution.viewport = &m_viewport;
        inputs.execution.scissorRect = &m_scissorRect;
        inputs.execution.outputViewport = &m_outputViewport;
        inputs.execution.outputScissorRect = &m_outputScissorRect;
        inputs.execution.frameConstants = frame ? &frame->constants : nullptr;

        inputs.lighting.lightSystem = &m_lightSystem;
        inputs.lighting.frameLight = frame ? &frame->light : nullptr;
        inputs.skybox = &m_skybox;
        inputs.camera.pv = m_cameraState.GetPV();
        inputs.camera.invPv = m_cameraState.GetInvPV();
        inputs.camera.pos = m_cameraState.GetPos();
        inputs.camera.right = m_cameraState.GetRight();
        inputs.camera.up = m_cameraState.GetUp();
        inputs.camera.forward = m_cameraState.GetForward();
        inputs.camera.proj = m_cameraState.GetProj();
        inputs.camera.mode = m_cameraState.GetCameraMode();
        // Same condition as policy.useSoftwareRayTracedDirectionalShadow. The SWRT texture is bound
        // whether or not it holds a trace yet: this runs before ShadowRenderPass dispatches, so the
        // cache state is the previous frame's. Readers skip it while dirColor.w == 2 (PBR_Shadow.hlsli,
        // VolumetricFog_Common.hlsli), and the dispatch callback sets that mode from the cache state
        // after the trace (RendererPassServices.cpp). Without SWRT, lazily ensure the raster shadow
        // resources so ShadowMapTex always gets a validly-allocated descriptor.
        const bool useSwrtDirectionalShadow =
            (m_settings.renderPathMode == RenderPathMode::Raster) &&
            m_settings.rasterSoftwareRayTracedDirectionalShadowEnabled &&
            m_renderTargetPool.GetSWRTShadowTexture().IsValid();
        if (useSwrtDirectionalShadow) {
            inputs.shadow.shadowSrv = m_renderTargetPool.GetSWRTShadowSrv();
        } else {
            m_lightSystem.EnsureDirectionalShadowResources();
            inputs.shadow.shadowSrv = m_lightSystem.GetShadowSrv();
        }
        inputs.shadow.spotShadowSrv = m_lightSystem.GetSpotShadowSrv();
        inputs.shadow.pointShadowSrv = m_lightSystem.GetPointShadowSrv();
        inputs.shadow.vsmSrv = m_lightSystem.GetVsmSrv();
        inputs.lighting.lightSrvTable = frame ? frame->light.lightSrvTable : GpuDescriptorHandle{};
        inputs.lighting.areaLightGpu = frame ? m_lightSystem.GetAreaLightGpuAddress(frame->light) : 0;
        inputs.lighting.ltcTableGpu = m_lightSystem.GetLtcTableGpuAddress();
        inputs.lighting.iesProfileGpu = m_lightSystem.GetIesProfileGpuAddress();
        inputs.lighting.iblSrvTable = m_skybox.GetIblSrvTable();
        inputs.lighting.iblSpecularSrvTable = m_skybox.GetIblSpecularSrvTable();
        m_reflectionProbes.FillLightingInputs(inputs.lighting, m_nullTextureSrv);
        if (m_gi.ProbeGrid().IsInitialized()) {
            inputs.lighting.giProbeGridCbGpu = m_gi.ProbeGrid().GetProbeGridCbGpuAddress();
            inputs.lighting.giProbeDataGpu = m_gi.ProbeGrid().GetProbeDataGpuVA();
        }
        inputs.ao.aoSrv = defaultAoSrv;
        const bool useSwrtReflection =
            (m_settings.renderPathMode == RenderPathMode::Raster) &&
            m_settings.rasterSoftwareRayTracedReflectionEnabled &&
            m_renderTargetPool.GetSWRTReflectionTexture().IsValid();
        inputs.reflectionSrv = useSwrtReflection
            ? m_renderTargetPool.GetSWRTReflectionSrv()
            : m_nullTextureSrv;
        inputs.restirLightingSrv = m_swrtReSTIRLightingReadable
            ? m_renderTargetPool.GetReSTIRShadowSrv()
            : m_nullTextureSrv;
        inputs.restirGISrv = m_swrtReSTIRGIReadable
            ? m_renderTargetPool.GetReSTIRGISrv()
            : m_nullTextureSrv;
        inputs.transmissionSceneColorSrv = m_renderTargetPool.GetTransmissionSceneColorCopyTexture().IsValid()
            ? m_renderTargetPool.GetTransmissionSceneColorCopySrv()
            : m_nullTextureSrv;
        inputs.transparentBackfaceDistanceSrv = m_renderTargetPool.GetTransparentBackfaceDistanceTexture().IsValid()
            ? m_renderTargetPool.GetTransparentBackfaceDistanceSrv()
            : m_nullTextureSrv;
        inputs.foamThicknessSrv = m_renderTargetPool.GetFoamThicknessTexture().IsValid()
            ? m_renderTargetPool.GetFoamThicknessSrv()
            : m_nullTextureSrv;
        inputs.transparentOitAccumSrv = m_renderTargetPool.GetTransparentOitAccumTexture().IsValid()
            ? m_renderTargetPool.GetTransparentOitAccumSrv()
            : m_nullTextureSrv;
        inputs.transparentOitRevealageSrv = m_renderTargetPool.GetTransparentOitRevealageTexture().IsValid()
            ? m_renderTargetPool.GetTransparentOitRevealageSrv()
            : m_nullTextureSrv;
        inputs.lighting.lightCbGpu = lightCbGpu;
        inputs.contactShadow.active = m_contactShadowMaskActiveThisFrame;
        for (uint32_t i = 0; i < RenderTargetPool::CONTACT_SHADOW_TARGET_COUNT; ++i) {
            inputs.contactShadow.srv[i] = m_contactShadowMaskActiveThisFrame
                ? m_renderTargetPool.GetContactShadowSrv(i)
                : m_nullTextureSrv;
        }
        inputs.subsurface.active = m_subsurfaceActiveThisFrame;
        for (uint32_t i = 0; i < RenderTargetPool::SUBSURFACE_TARGET_COUNT; ++i) {
            inputs.subsurface.srv[i] = m_subsurfaceActiveThisFrame
                ? m_renderTargetPool.GetSubsurfaceSrv(i)
                : m_nullTextureSrv;
        }
        inputs.lightmapScreenSrv = m_lightmapScreenActiveThisFrame
            ? m_renderTargetPool.GetLightmapScreenSrv()
            : m_nullTextureSrv;
        FillWaterCausticsInputs(inputs.lighting);
        FillUnderwaterInputs(inputs.lighting, inputs.camera.pos);
        inputs.sceneTimeSec = m_sceneTime;

        // GBuffer SRV inputs for deferred/composition passes.
        inputs.gbuffer.albedoSrv   = m_renderTargetPool.GetGBufferAlbedoSrv();
        inputs.gbuffer.materialSrv = m_renderTargetPool.GetGBufferMaterialSrv();
        inputs.gbuffer.emissiveSrv = m_renderTargetPool.GetGBufferEmissiveSrv();
        inputs.gbuffer.specularWorkflowSrv = m_renderTargetPool.GetGBufferSpecularWorkflowSrv();
        inputs.gbuffer.albedoResource =
            m_renderTargetPool.GetGBufferAlbedo().IsValid() ? m_renderTargetPool.GetGBufferAlbedo().Get() : nullptr;
        inputs.gbuffer.normalResource =
            m_renderTargetPool.GetGBufferNormal().IsValid() ? m_renderTargetPool.GetGBufferNormal().Get() : nullptr;
        inputs.gbuffer.materialResource =
            m_renderTargetPool.GetGBufferMaterial().IsValid() ? m_renderTargetPool.GetGBufferMaterial().Get() : nullptr;
        inputs.gbuffer.emissiveResource =
            m_renderTargetPool.GetGBufferEmissive().IsValid() ? m_renderTargetPool.GetGBufferEmissive().Get() : nullptr;
        inputs.gbuffer.specularWorkflowResource =
            m_renderTargetPool.GetGBufferSpecularWorkflow().IsValid() ? m_renderTargetPool.GetGBufferSpecularWorkflow().Get() : nullptr;

        // Runtime AO resources. SSAO and RTAO share the same AO consumption slot in lighting.
        inputs.gbuffer.depthSrv = m_renderTargetPool.GetDepthSrv();
        inputs.gbuffer.normalSrv = m_renderTargetPool.GetGBufferNormal().IsValid()
            ? m_renderTargetPool.GetGBufferNormalSrv()
            : m_nullTextureSrv;
        inputs.gbuffer.depthResource = m_renderTargetPool.GetDepth().IsValid() ? m_renderTargetPool.GetDepth().Get() : nullptr;
        if (m_renderTargetPool.GetSceneColorTexture().IsValid() &&
            m_renderTargetPool.GetSSRSceneColorCopyTexture().IsValid() &&
            m_renderTargetPool.GetSSRReflectionTexture().IsValid()) {
            inputs.ssr.sceneColorResource = m_renderTargetPool.GetSceneColorTexture().Get();
            inputs.ssr.sceneColorCopyResource = m_renderTargetPool.GetSSRSceneColorCopyTexture().Get();
            inputs.ssr.reflectionResource = m_renderTargetPool.GetSSRReflectionTexture().Get();
            inputs.ssr.sceneColorRtv = m_renderTargetPool.GetSceneColorRtv();
            inputs.ssr.sceneColorCopySrv = m_renderTargetPool.GetSSRSceneColorCopySrv();
            inputs.ssr.reflectionSrv = m_renderTargetPool.GetSSRReflectionSrv();
            inputs.ssr.reflectionUav = m_renderTargetPool.GetSSRReflectionUav();
        }
        // GetEffectiveAmbientOcclusionMode folds runtimeAoEnabled in once, so the predicates and the
        // switch below cannot disagree about what "runtime AO off" means. The RayTracedAOOnly arm of
        // that switch used to read the raw setting and bound the SWRT AO texture even with the master
        // switch off, which is the same hole the native path had at RendererNativeFrame.cpp.
        const RendererEnums::AmbientOcclusionMode effectiveAoMode = GetEffectiveAmbientOcclusionMode();
        const bool usesSsaoAo =
            UsesSsaoRuntimeAmbientOcclusion(effectiveAoMode, m_settings.runtimeAoMethod);
        const bool usesRayTracedAo =
            UsesRayTracedRuntimeAmbientOcclusion(effectiveAoMode, m_settings.runtimeAoMethod);
        // The SWRT AO texture is created without initial data and stays unwritten until the
        // async BVH build has published (progressive boot), so bind it only once a dispatch
        // has succeeded at its current size.
        const bool swrtAoReadable =
            m_renderTargetPool.GetSWRTAmbientOcclusionTexture().IsValid() &&
            m_rayTracing.Executor().IsAmbientOcclusionValid();
        inputs.ao.ssaoRtv = m_renderTargetPool.GetSSAORtv();
        inputs.ao.ssaoResource =
            (usesSsaoAo && m_renderTargetPool.GetSSAOTexture().IsValid()) ? m_renderTargetPool.GetSSAOTexture().Get() : nullptr;
        inputs.ao.ssaoRawSrv =
            (usesSsaoAo && m_renderTargetPool.GetSSAOTexture().IsValid()) ? m_renderTargetPool.GetSSAOSrv() : m_nullTextureSrv;
        inputs.ao.ssaoBlurRtv = m_renderTargetPool.GetSSAOBlurRtv();
        inputs.ao.ssaoBlurResource =
            (usesSsaoAo && m_renderTargetPool.GetSSAOBlurTexture().IsValid()) ? m_renderTargetPool.GetSSAOBlurTexture().Get() : nullptr;
        switch (effectiveAoMode) {
        case RendererEnums::AmbientOcclusionMode::MaterialOnly:
            inputs.ao.screenSpaceAoSrv = defaultAoSrv;
            break;
        case RendererEnums::AmbientOcclusionMode::RuntimeAOOnly:
        case RendererEnums::AmbientOcclusionMode::Hybrid:
            if (usesRayTracedAo) {
                inputs.ao.screenSpaceAoSrv =
                    swrtAoReadable ? m_renderTargetPool.GetSWRTAmbientOcclusionSrv() : defaultAoSrv;
            } else if (usesSsaoAo && m_ssaoTemporalActiveThisFrame) {
                inputs.ao.screenSpaceAoSrv = m_renderTargetPool.GetSSAOTemporalSrv(m_ssaoTemporalWriteIndex);
            } else if (usesSsaoAo) {
                inputs.ao.screenSpaceAoSrv =
                    m_renderTargetPool.GetSSAOBlurTexture().IsValid() ? m_renderTargetPool.GetSSAOBlurSrv()
                    : m_renderTargetPool.GetSSAOTexture().IsValid() ? m_renderTargetPool.GetSSAOSrv()
                    : defaultAoSrv;
            } else {
                // runtimeAoEnabled is false: the SSAO pass above is a no-op and never refreshes
                // SSAOBlur/SSAO, so binding those textures here would keep showing whatever AO was
                // baked into them the last time Runtime AO was on. Fall back to the flat white SRV
                // so disabling Runtime AO actually removes AO instead of freezing the last frame.
                inputs.ao.screenSpaceAoSrv = defaultAoSrv;
            }
            break;
        case RendererEnums::AmbientOcclusionMode::RayTracedAOOnly:
            inputs.ao.screenSpaceAoSrv =
                swrtAoReadable ? m_renderTargetPool.GetSWRTAmbientOcclusionSrv() : defaultAoSrv;
            break;
        default:
            inputs.ao.screenSpaceAoSrv = defaultAoSrv;
            break;
        }

        // Push Runtime AO CB for the SSAO generator. RTAO uses the same tuning fields in SWRTExecutor.
        if (frame && usesSsaoAo) {
            const float ssaoExtra0[4] = {
                m_settings.runtimeAoRadius,
                m_settings.runtimeAoBias,
                m_settings.runtimeAoIntensity,
                m_settings.runtimeAoThickness
            };
            const float ssaoExtra1[4] = {
                m_viewport.Width,
                m_viewport.Height,
                (m_viewport.Width > 0.0f) ? 1.0f / m_viewport.Width : 0.0f,
                (m_viewport.Height > 0.0f) ? 1.0f / m_viewport.Height : 0.0f,
            };
            const float ssaoExtra2[4] = {
                m_cameraState.GetPos()[0],
                m_cameraState.GetPos()[1],
                m_cameraState.GetPos()[2],
                static_cast<float>(m_settings.runtimeAoQuality)
            };
            // SSAO_PS / SSAO_Blur_PS u_ssaoStability(2); all zero = the old SSAO. The noise rotation only moves
            // per frame while temporal accumulation averages it.
            const float ssaoExtra3[4] = {
                static_cast<float>(m_ssaoStability.noise),
                static_cast<float>(m_ssaoStability.blur),
                m_ssaoStability.minRadiusPixels,
                m_ssaoTemporalActiveThisFrame ? static_cast<float>(m_ssaoTemporalFrame % 1024u + 1u) : 0.0f,
            };
            // GTAO / CORTAO read far taps from the depth mip atlas that SSAORenderPass writes first (z = 1). Without
            // the atlas (setting off, or allocation failed) they sample full-res depth as before.
            const bool gtao = RendererEnums::IsGtaoOrCortao(m_settings.runtimeAoMethod);
            const bool cortao = m_settings.runtimeAoMethod == RendererEnums::RuntimeAmbientOcclusionMethod::CORTAO;
            const bool gtaoDepthMips = gtao && m_settings.runtimeAoGtaoDepthMips &&
                m_renderTargetPool.GetSSAOTexture().IsValid() &&
                m_renderTargetPool.EnsureSSAODepthMips(*m_device, m_renderTargetPool.GetSSAOWidth(),
                                                       m_renderTargetPool.GetSSAOHeight());
            inputs.ao.ssaoDepthMipsSrv = gtaoDepthMips ? m_renderTargetPool.GetSSAODepthMipsSrv() : m_nullTextureSrv;
            if (gtaoDepthMips) {
                inputs.ao.ssaoDepthMipsResource = m_renderTargetPool.GetSSAODepthMipsTexture().Get();
                inputs.ao.ssaoDepthMipsRtv = m_renderTargetPool.GetSSAODepthMipsRtv();
                GetGtaoDepthMipAtlasSize(m_renderTargetPool.GetSSAOWidth(), m_renderTargetPool.GetSSAOHeight(),
                                         inputs.ao.ssaoDepthMipsWidth, inputs.ao.ssaoDepthMipsHeight);
            }
            const float ssaoExtra4[4] = {
                m_ssaoStability.blurDepthTolerance,
                cortao ? 2.0f : (gtao ? 1.0f : 0.0f),
                gtaoDepthMips ? 1.0f : 0.0f,
                m_runtimeAoBentNormalActiveThisFrame ? 1.0f : 0.0f,
            };
            inputs.ao.ssaoCbGpu = m_frameCoordinator.PushCameraCB(
                *frame, m_cameraState.GetPV(), m_cameraState.GetInvPV(), ssaoExtra0, ssaoExtra1, ssaoExtra2,
                ssaoExtra3, ssaoExtra4);

            if (m_ssaoTemporalActiveThisFrame) {
                // SSAO_Temporal_PS: previous PV in the first matrix slot, current inverse PV in the second.
                const float temporalParams[4] = {
                    m_ssaoStability.temporalAlpha,
                    m_ssaoStability.temporalDepthTolerance,
                    m_ssaoTemporalHistoryValid ? 1.0f : 0.0f,
                    m_ssaoStability.temporalClamp ? 1.0f : 0.0f,
                };
                const float cameraPos[4] = { m_cameraState.GetPos()[0], m_cameraState.GetPos()[1], m_cameraState.GetPos()[2], 0.0f };
                const float prevCameraPos[4] = { m_ssaoPrevCameraPos[0], m_ssaoPrevCameraPos[1], m_ssaoPrevCameraPos[2], 0.0f };
                inputs.ao.ssaoTemporalCbGpu = m_frameCoordinator.PushCameraCB(
                    *frame, m_ssaoPrevCameraPV, m_cameraState.GetInvPV(), temporalParams, ssaoExtra1, cameraPos,
                    prevCameraPos);
                inputs.ao.ssaoBlurSrv = m_renderTargetPool.GetSSAOBlurSrv();
                inputs.ao.ssaoTemporalHistorySrv = m_renderTargetPool.GetSSAOTemporalSrv(m_ssaoTemporalWriteIndex ^ 1u);
                std::memcpy(m_ssaoPrevCameraPV, m_cameraState.GetPV(), sizeof(m_ssaoPrevCameraPV));
                std::memcpy(m_ssaoPrevCameraPos, m_cameraState.GetPos(), sizeof(m_ssaoPrevCameraPos));
                m_ssaoTemporalHistoryValid = true;
                ++m_ssaoTemporalFrame;
            }
        }

        return inputs;
    }

    RenderPassExecutionServices RenderEngine::BuildRenderPassExecutionServices(
        const DrawSceneItemsCallback& drawItems,
        const DrawShadowItemsCallback& drawShadowItems,
        bool useMeshShader)
    {
        RenderPassExecutionServices services{};
        // The cluster path (drawClusterItems) replaces the VS OpaqueGBuffer draw for static
        // opaque items when active, so the VS loop must not also draw them -- otherwise every
        // static opaque item would be rasterized twice. Transparent items always go through the
        // VS path; the cluster path only covers static opaque geometry. Dynamic-vertex items have no
        // clusters (SceneSubmitter leaves their DAGs empty), so the VS loop still draws those.
        services.drawOpaqueItems = [drawItems, useMeshShader]() { drawItems(false, useMeshShader, true); };
        services.drawOpaqueItemsVertexPath = [drawItems]() { drawItems(false, false, false); };
        services.drawTransparentItems = [drawItems]() { drawItems(true, false, false); };
        services.drawShadowItems = drawShadowItems;
        services.copySceneColorForTransmission = []() { return true; };
        return services;
    }


    RenderEngine::RenderEngine()
        : m_gi(m_rayTracing)
        , m_sceneSynchronizer(std::make_unique<SceneSynchronizer>(m_sceneSubmitter,
                                                                  m_cameraState,
                                                                  m_rayTracing.Scene(),
                                                                  m_rayTracing.Executor(),
                                                                  m_drawCommandBuilder,
                                                                  m_deltaTime,
                                                                  m_viewport))
        , m_environmentManager(std::make_unique<EnvironmentManager>(m_skybox, m_rayTracing.Executor()))
    {
        ScopedPerfTimer perfTimer("Renderer::Renderer");

        m_renderPassBuilderCatalog = RenderPassBuilderCatalog::CreateDefault();

        // The device does not exist yet, so nothing here can report real capabilities. These are
        // placeholders that assume everything is supported, which is only safe because the passes
        // built from them do not gate on capabilities -- HardwareRayTracingPassBuilder is the one
        // builder that does, and it is deliberately NOT built here. InitializeCore builds it once
        // the device can answer honestly; until then m_passes.rayTracingRenderPass stays null.
        RenderPassBuildContext buildContext{};
        buildContext.capabilities.supportsFeatureRenderPasses = true;
        buildContext.capabilities.supportsD3D12CompatibilitySurface = true;
        buildContext.capabilities.supportsHardwareRayTracing = true;
        buildContext.capabilities.supportsComputeQueue = true;
        buildContext.capabilities.supportsSwapChain = true;

        auto builtins = m_renderPassBuilderCatalog.BuildBuiltinSequencePasses(buildContext);
        m_passes.shadowRenderPass = std::dynamic_pointer_cast<ShadowRenderPass>(
            builtins[static_cast<size_t>(RenderPassType::Shadow)]);
        m_passes.opaqueGBufferRenderPass = std::dynamic_pointer_cast<GBufferRenderPass>(
            builtins[static_cast<size_t>(RenderPassType::OpaqueGBuffer)]);
        m_passes.lightingRenderPass = std::dynamic_pointer_cast<DeferredLightingRenderPass>(
            builtins[static_cast<size_t>(RenderPassType::Lighting)]);
        m_passes.transparentLightingRenderPass = std::dynamic_pointer_cast<TransparentLightingRenderPass>(
            builtins[static_cast<size_t>(RenderPassType::TransparentLighting)]);
        m_passes.transparentBackfaceDistanceRenderPass = std::dynamic_pointer_cast<TransparentBackfaceDistanceRenderPass>(
            builtins[static_cast<size_t>(RenderPassType::TransparentBackfaceDistance)]);
        m_passes.transparentCompositeRenderPass = std::dynamic_pointer_cast<TransparentCompositeRenderPass>(
            builtins[static_cast<size_t>(RenderPassType::TransparentComposite)]);
        m_passes.transparentSceneColorCopyRenderPass = std::dynamic_pointer_cast<TransparentSceneColorCopyRenderPass>(
            builtins[static_cast<size_t>(RenderPassType::TransparentSceneColorCopy)]);
        m_passes.skyboxRenderPass = std::dynamic_pointer_cast<SkyboxRenderPass>(
            builtins[static_cast<size_t>(RenderPassType::Skybox)]);
        m_passes.postProcessRenderPass = std::dynamic_pointer_cast<PostProcessRenderPass>(
            builtins[static_cast<size_t>(RenderPassType::PostProcess)]);
        m_passes.ssaoRenderPass = std::dynamic_pointer_cast<SSAORenderPass>(
            builtins[static_cast<size_t>(RenderPassType::RuntimeAO)]);
        m_passes.ssaoBlurRenderPass = std::dynamic_pointer_cast<SSAOBlurRenderPass>(
            builtins[static_cast<size_t>(RenderPassType::RuntimeAOBlur)]);
        m_passes.screenSpaceReflectionRenderPass = std::dynamic_pointer_cast<ScreenSpaceReflectionRenderPass>(
            builtins[static_cast<size_t>(RenderPassType::ScreenSpaceReflection)]);
        m_passes.screenSpaceReflectionCompositeRenderPass = std::dynamic_pointer_cast<ScreenSpaceReflectionCompositeRenderPass>(
            builtins[static_cast<size_t>(RenderPassType::ScreenSpaceReflectionComposite)]);
        m_passes.softwareReflectionRenderPass = std::dynamic_pointer_cast<SoftwareReflectionRenderPass>(
            builtins[static_cast<size_t>(RenderPassType::SoftwareReflection)]);
        m_passes.softwareReflectionCompositeRenderPass = std::dynamic_pointer_cast<SoftwareReflectionCompositeRenderPass>(
            builtins[static_cast<size_t>(RenderPassType::SoftwareReflectionComposite)]);
        m_passes.proceduralSkyRenderPass = std::dynamic_pointer_cast<ProceduralSkyRenderPass>(
            builtins[static_cast<size_t>(RenderPassType::ProceduralSky)]);
        m_passes.volumetricCloudRenderPass = std::dynamic_pointer_cast<VolumetricCloudRenderPass>(
            m_renderPassBuilderCatalog.Build(RenderPassBuilderId::VolumetricCloud, buildContext));
        // Not part of the catalog: the virtual-geometry cluster path has no builder-specific
        // construction inputs (see MeshShaderRenderPass.h), so it is built directly here.
        m_passes.meshShaderRenderPass = std::make_shared<MeshShaderRenderPass>();
        m_debugVisualization.Bind(
            std::dynamic_pointer_cast<DebugProbeGridRenderPass>(
                m_renderPassBuilderCatalog.Build(RenderPassBuilderId::DebugProbeGrid, buildContext)),
            [this] { EnsureDebugProbeGridPassInserted(); });
        m_passes.fluidSurfaceRenderPass = std::dynamic_pointer_cast<FluidSurfaceRenderPass>(
            m_renderPassBuilderCatalog.Build(RenderPassBuilderId::FluidSurface, buildContext));
        m_passes.fluidDebugParticlesRenderPass = std::make_shared<FluidDebugParticlesRenderPass>();
        m_passes.particleRenderPass = std::dynamic_pointer_cast<ParticleRenderPass>(
            m_renderPassBuilderCatalog.Build(RenderPassBuilderId::Particles, buildContext));
        m_passes.crowdRenderPass = std::make_shared<CrowdRenderPass>();
        m_passes.crowdRenderPass->SetCrowdSystem(&m_crowdSystem);
        m_passes.wireframeOverlayRenderPass = std::make_shared<WireframeOverlayRenderPass>();
        m_passes.deferredDecalRenderPass = std::make_shared<DeferredDecalRenderPass>();
        m_passes.ssaoTemporalRenderPass = std::make_shared<SSAOTemporalRenderPass>();
        m_passes.contactShadowRenderPasses[0] = std::make_shared<ContactShadowRenderPass>(ContactShadowRenderPass::Stage::Mask);
        m_passes.contactShadowRenderPasses[1] = std::make_shared<ContactShadowRenderPass>(ContactShadowRenderPass::Stage::BlurH);
        m_passes.contactShadowRenderPasses[2] = std::make_shared<ContactShadowRenderPass>(ContactShadowRenderPass::Stage::BlurV);
        m_passes.subsurfaceRenderPasses[0] = std::make_shared<SubsurfaceScatteringRenderPass>(SubsurfaceScatteringRenderPass::Stage::BlurH);
        m_passes.subsurfaceRenderPasses[1] = std::make_shared<SubsurfaceScatteringRenderPass>(SubsurfaceScatteringRenderPass::Stage::BlurV);
        m_passes.lightmapResolveRenderPass = std::make_shared<LightmapResolveRenderPass>();
        m_passes.swrtAmbientOcclusionRenderPass = std::make_shared<SwrtAmbientOcclusionRenderPass>();
        m_passes.swrtReSTIRLightingRenderPass = std::make_shared<SwrtReSTIRLightingRenderPass>();
        m_passes.toonEdgeRenderPass = std::make_shared<ToonEdgeRenderPass>();
        m_passes.volumetricFogRenderPass = std::make_shared<VolumetricFogRenderPass>();
        m_passes.volumetricFogRenderPass->SetWaterFogSheet(&m_waterFogSheet, &m_fluidSim);
        m_passes.volumetricFogRenderPass->SetWindHaze(&m_windHaze);
        m_passes.aerialPerspectiveRenderPass = std::make_shared<AerialPerspectiveRenderPass>();
        m_passes.virtualShadowRenderPass = std::make_shared<VirtualShadow::VirtualShadowRenderPass>();

        m_passRegistry.SetBuiltinPasses(builtins);

        m_passRegistry.UseDefaultRenderNodePreset();
    }

    RenderEngine::~RenderEngine()
    {
        WaitForGPU();

        if (m_computeFrameFenceEvent) {
            CloseHandle(m_computeFrameFenceEvent);
            m_computeFrameFenceEvent = nullptr;
        }

        m_smokeSurfaceGpu.reset();
        m_crowdSystem.Shutdown();
        if (m_passes.oceanSurfaceRenderPass && m_device) m_passes.oceanSurfaceRenderPass->ReleaseMesh(*m_device);
        if (m_passes.foamSpriteRenderPass && m_device) m_passes.foamSpriteRenderPass->Release(*m_device);
        if (m_passes.fireworkSpriteRenderPass && m_device) m_passes.fireworkSpriteRenderPass->Release(*m_device);
        if (m_passes.gaussianSplatRenderPass && m_device) m_passes.gaussianSplatRenderPass->Release(*m_device);
        if (m_passes.lightmapResolveRenderPass && m_device) m_passes.lightmapResolveRenderPass->Release(*m_device);
        if (m_passes.particleVolumeRenderPass) m_passes.particleVolumeRenderPass->Shutdown();
        if (m_passes.virtualShadowRenderPass) m_passes.virtualShadowRenderPass->FrameRenderer().Shutdown();

        m_frameCoordinator.Shutdown(m_lightSystem);

        m_skybox.Shutdown();

        if (m_comInitialized) {
            CoUninitialize();
            m_comInitialized = false;
        }
    }

    // Renderer::Initialize ↁERendererInitialization.cpp

    // Back buffer management is now delegated to RenderTargetPool.

    void RenderEngine::WaitForGPU()
    {
        if (m_device) {
            m_device->WaitForGPU();
        }
    }

    bool RenderEngine::IsHardwareRayTracingSupported() const
    {
        return m_device ? m_device->GetCapabilities().supportsHardwareRayTracing : false;
    }

    const RhiBackendCapabilities& RenderEngine::GetBackendCapabilities() const
    {
        static const RhiBackendCapabilities kNoCapabilities{};
        return m_device ? m_device->GetCapabilities() : kNoCapabilities;
    }

    void RenderEngine::SetRenderPathMode(RenderPathMode mode)
    {
        if (mode != RenderPathMode::Raster &&
            mode != RenderPathMode::HardwareRayTracing) {
            mode = RenderPathMode::Raster;
        }

        if (mode == RenderPathMode::HardwareRayTracing &&
            !IsHardwareRayTracingSupported()) {
            mode = RenderPathMode::Raster;
        }

        m_settings.renderPathMode = mode;

        if (m_settings.renderPathMode != RenderPathMode::Raster) {
            m_settings.gBufferDebugView = GBufferDebugView::FinalLit;
        }

        EnsureVolumetricCloudPassInserted();
        EnsureMeshShaderPassInserted();
        EnsureCrowdPassInserted();
        EnsureWireframeOverlayPassInserted();
        EnsureDeferredDecalPassInserted();
        EnsureAerialPerspectivePassInserted();
    }

    void RenderEngine::SetVolumetricCloudEnabled(bool e)
    {
        m_settings.volumetricCloudEnabled = e;
        if (m_passes.volumetricCloudRenderPass) {
            m_passes.volumetricCloudRenderPass->SetEnabled(e);
        }
        if (e) {
            EnsureVolumetricCloudPassInserted();
        }
    }

    void RenderEngine::SetDirectionalLightSettings(const DirectionalLightSettings& settings)
    {
        m_lightSystem.SetDirectionalLightSettings(settings);
    }

    RenderEngine::DirectionalLightSettings RenderEngine::GetDirectionalLightSettings() const
    {
        return m_lightSystem.GetDirectionalLightSettings();
    }

    bool RenderEngine::GetOverlayDeviceContext(RhiOverlayDeviceContext& context) const
    {
        return m_device && m_device->GetOverlayDeviceContext(context);
    }

    bool RenderEngine::SupportsUIOverlay() const
    {
        if (SupportsD3D12OverlayRendering()) {
            return true;
        }
        RhiOverlayDeviceContext context{};
        return GetOverlayDeviceContext(context);
    }

    void RenderEngine::ResizeViewport(UINT width, UINT height)
    {
        if (width == 0 || height == 0 || !m_device) {
            return;
        }

        if (UsesNativeBackendFrame(*m_device)) {
            m_device->WaitForGPU();
            m_viewport = { 0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f };
            m_scissorRect = { 0, 0, static_cast<LONG>(width), static_cast<LONG>(height) };
            if (!m_device->ResizeBackendSwapChain(width, height)) {
                DebugLog("Renderer::ResizeViewport: native backend swapchain resize failed; viewport state was updated only.\n");
            }
            return;
        }

        m_device->WaitForGPU();
        m_frameCoordinator.ResetFrameFenceValues();

        m_renderTargetPool.ReleaseBackBuffers();

        // render.hdr / RenderSettings::enableHdrOutput only take effect here, at the next resize,
        // rather than the instant the setting changes: switching the swap chain's format and
        // colour space needs ResizeBuffers + SetColorSpace1, and this is the one place in the
        // non-native (DX12 raster) path that already tears down and recreates the swap chain's
        // buffers. m_device->SupportsHdr10Output() also folds in the display capability check
        // (Dx12GraphicsDeviceInit.cpp), so an unsupported display silently stays on
        // DXGI_FORMAT_R8G8B8A8_UNORM even with the setting on.
        const bool wantHdrOutput = m_settings.enableHdrOutput && m_device->SupportsHdr10Output();
        const DXGI_FORMAT swapChainFormat =
            wantHdrOutput ? DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;

        HRESULT hr = m_device->GetSwapChain()->ResizeBuffers(GetBackBufferCount(), width, height, swapChainFormat, 0);
        if (FAILED(hr)) {
            DebugLog("ResizeBuffers failed\n");
            return;
        }

        // SetHdr10ColorSpaceEnabled re-checks swap-chain-level colour-space support
        // (CheckColorSpaceSupport) before calling SetColorSpace1, and falls back to SDR colour
        // space if that check fails even though the format above already switched. m_hdrOutputActive
        // records what actually happened so ToneMapSceneColor's PQ-encode branch only runs when the
        // backbuffer really is DXGI_FORMAT_R10G10B10A2_UNORM in the HDR10 colour space.
        //
        // Skipped entirely (no SetColorSpace1 call at all) when HDR was never requested and is not
        // currently active, so an ordinary window resize with the feature untouched stays exactly
        // as before this feature existed.
        if (wantHdrOutput || m_hdrOutputActive) {
            m_hdrOutputActive = m_device->SetHdr10ColorSpaceEnabled(wantHdrOutput);
        }

        if (!m_renderTargetPool.InitializeBackBuffers(*m_device, m_device->GetSwapChain(), GetBackBufferCount())) {
            DebugLog("Back buffer target rebuild failed\n");
            return;
        }

        m_windowWidth = width;
        m_windowHeight = height;
        if (m_viewOutputEnabled) {
            // The view keeps its own size (ViewportPresenter sets it); only the format may follow
            // the swap chain's HDR switch.
            const UINT viewW = m_viewOutputs[0].Width();
            const UINT viewH = m_viewOutputs[0].Height();
            const UINT slots = m_viewOutputSlots;
            m_viewOutputEnabled = false;
            m_renderTargetPool.SetBackBufferOverride(nullptr, {});
            for (ViewOutputTarget& target : m_viewOutputs) {
                target.Release();
            }
            SetViewOutput(true, viewW, viewH, slots);
            if (m_viewOutputEnabled) {
                return;
            }
        }
        ApplyRenderSize(width, height);
    }

    void RenderEngine::ApplyRenderSize(UINT width, UINT height)
    {
        if (width == 0 || height == 0 || !m_device) {
            return;
        }
        m_device->WaitForGPU();
        m_outputWidth = width;
        m_outputHeight = height;
        m_outputViewport = { 0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f };
        m_outputScissorRect = { 0, 0, static_cast<LONG>(width), static_cast<LONG>(height) };
        m_appliedRenderScale = GetEffectiveRenderScale();
        width = std::max(1u, static_cast<UINT>(std::lround(width * m_appliedRenderScale)));
        height = std::max(1u, static_cast<UINT>(std::lround(height * m_appliedRenderScale)));
        m_viewport = { 0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f };
        m_scissorRect = { 0, 0, static_cast<LONG>(width), static_cast<LONG>(height) };
        m_motionVectorHistoryValid = false;

        m_renderTargetPool.OnResize(*m_device, width, height);
        m_sceneColorHistoryValid = false;

        // Recreate SSAO resources at new size (OnResize resets them, EnsureSSAO recreates)
        if (!m_renderTargetPool.EnsureSSAO(*m_device, width, height)) {
            DebugLog("SSAO resource resize failed\n");
        }

        if (!m_renderTargetPool.EnsureGBuffer(*m_device, width, height)) {
            DebugLog("GBuffer resource resize failed\n");
        }

        if (!m_renderTargetPool.EnsureRayTracingOutput(*m_device, width, height)) {
            DebugLog("Ray tracing resource resize failed\n");
        }
        m_rayTracing.Executor().InvalidateCache();
    }

    void RenderEngine::RefreshEnvironmentAssets()
    {
        if (m_device) {
            m_device->WaitForGPU();
        }
        m_environmentManager->RefreshEnvironmentAssets();
    }

    void RenderEngine::SetAtmosphereSky(const AtmosphereSkySettings& settings)
    {
        const bool wasEnabled = m_skybox.GetAtmosphereSky().enabled;
        if (wasEnabled != settings.enabled && m_device) {
            m_device->WaitForGPU();
        }
        m_skybox.SetAtmosphereSky(settings);
        if (wasEnabled && !settings.enabled) {
            // Back to the uploaded sky: the next frame re-uploads it from the stored source data.
            m_environmentManager->RefreshEnvironmentAssets();
        }
    }

    bool RenderEngine::SetSkyStarCatalog(const std::vector<float>& packed)
    {
        if (m_device) {
            m_device->WaitForGPU();
        }
        return m_skybox.SetStarCatalog(packed);
    }

    void RenderEngine::SetSkyboxHdrEquirectData(std::vector<float> pixels, UINT width, UINT height)
    {
        m_environmentManager->SetSkyboxHdrEquirectData(std::move(pixels), width, height);
    }

    void RenderEngine::AdoptPregeneratedIbl(IblSystem::GeneratedIblData&& data)
    {
        m_environmentManager->AdoptPregeneratedIblData(std::move(data));
        m_readyState.skyboxIblReady.store(true, std::memory_order_release);
    }

    void RenderEngine::SetSkyboxLdrEquirectData(std::vector<uint8_t> pixels, UINT width, UINT height)
    {
        m_environmentManager->SetSkyboxLdrEquirectData(std::move(pixels), width, height);
    }

    void RenderEngine::SetSkyboxLdrCubemapFacesData(std::vector<std::vector<uint8_t>> facePixels, UINT width, UINT height)
    {
        m_environmentManager->SetSkyboxLdrCubemapFacesData(std::move(facePixels), width, height);
    }

    void RenderEngine::SetSkyboxLoadFormat(SkyboxLoadFormat format)
    {
        m_environmentManager->SetSkyboxLoadFormat(format);
    }


    void RenderEngine::UpdateCameraCB(const RenderCameraProxy* camera)
    {
        m_sceneSynchronizer->UpdateCameraCB(camera);
    }

    void RenderEngine::SubmitRenderProxies(std::vector<RenderProxy>&& proxies)
    {
        m_sceneSynchronizer->SubmitRenderProxies(std::move(proxies));
    }

    void RenderEngine::SubmitSkinnedRenderProxies(std::vector<SkinnedRenderProxy>&& proxies)
    {
        if (!m_device) {
            return;
        }
        if (UsesNativeBackendFrame(*m_device)) {
            m_sceneSubmitter.SubmitSkinnedRenderProxies(std::move(proxies));
            return;
        }
        const UINT backIndex = m_device->GetSwapChain()->GetCurrentBackBufferIndex();
        auto* frame = m_frameCoordinator.GetFrameContext(backIndex);
        if (!frame) return;
        m_sceneSubmitter.SubmitSkinnedRenderProxies(std::move(proxies), &frame->constants);
    }

    void RenderEngine::ClearSubmittedRenderProxies()
    {
        if (m_device) {
            m_device->WaitForGPU();
        }
        m_sceneSynchronizer->ClearSubmittedRenderProxies();
        m_sceneSubmitter.ClearSkinnedRenderProxies();
    }

    void RenderEngine::ClearRenderObjects()
    {
        if (m_device) {
            m_device->WaitForGPU();
        }
        m_sceneSynchronizer->ClearRenderObjects();
        m_sceneSubmitter.ClearSkinnedRenderProxies();
    }

    bool RenderEngine::UpdateStaticMeshVertices(size_t meshIndex, const Vertex* vertices, size_t count)
    {
        const auto& items = m_meshBuffer.Items();
        if (!m_device || !vertices || meshIndex >= items.size()) {
            return false;
        }
        const MeshBuffer::GPUItem& item = items[meshIndex];
        if (!item.rhiVb.IsValid() || item.vertexCount != count) {
            return false;
        }
        if (!m_meshBuffer.IsVertexBufferCpuWritable(meshIndex)) {
            static bool s_logged = false;
            if (!s_logged) {
                s_logged = true;
                DebugLog("Renderer::UpdateStaticMeshVertices: the mesh's vertex buffer is GpuOnly; mark the mesh with "
                         "StaticModel::SetDynamicVertices(i, true) to keep it CpuToGpu.\n");
            }
            return false;
        }
        return m_device->UpdateRhiBuffer(item.rhiVb, 0, vertices, sizeof(Vertex) * count);
    }

    bool RenderEngine::UpdateStaticMeshDynamicVertices(size_t meshIndex, const Vertex* vertices, size_t vertexCount,
                                                   size_t firstVertex, size_t count, size_t* writtenVertices)
    {
        if (!m_device) {
            return false;
        }
        // One more copy than frames in flight: BeginFrame waits for the frame GetBackBufferCount() back.
        return m_meshBuffer.WriteDynamicVertices(meshIndex, vertices, vertexCount, firstVertex, count,
                                                 GetBackBufferCount() + 1, m_renderCallCounter, writtenVertices);
    }

    bool RenderEngine::SetOceanSurfaceMesh(const Vertex* vertices, size_t vertexCount, const uint32_t* indices,
                                       size_t indexCount)
    {
        if (!EnsureOceanSurfacePass()) {
            return false;
        }
        // The old ring copies may still be read by frames in flight.
        WaitForGPU();
        if (!m_passes.oceanSurfaceRenderPass->SetMesh(*m_device, vertices, vertexCount, indices, indexCount)) {
            return false;
        }
        EnsureOceanSurfacePassInserted();
        return true;
    }

    bool RenderEngine::UpdateOceanSurfaceVertices(const Vertex* vertices, size_t vertexCount)
    {
        if (!m_device || !m_passes.oceanSurfaceRenderPass) {
            return false;
        }
        return m_passes.oceanSurfaceRenderPass->UpdateVertices(*m_device, vertices, vertexCount, m_renderCallCounter);
    }

    bool RenderEngine::UpdateOceanSurfaceRipples(const float* slopes, uint32_t resolution)
    {
        if (!m_device || !m_passes.oceanSurfaceRenderPass) {
            return false;
        }
        return m_passes.oceanSurfaceRenderPass->UpdateRipples(*m_device, slopes, resolution, m_renderCallCounter);
    }

    bool RenderEngine::UpdateOceanSurfaceHeights(const float* heights, uint32_t side, float originX, float originZ,
                                             float cellSize)
    {
        if (!m_device) {
            return false;
        }
        if (!m_oceanSurfaceHeights.Update(*m_device, heights, side, originX, originZ, cellSize, m_renderCallCounter)) {
            return false;
        }
        // The underwater fog needs the heights to know where the camera is; create it with the first upload.
        if (EnsureUnderwaterPasses()) {
            EnsureUnderwaterPassesInserted();
        }
        return true;
    }

    void RenderEngine::ClearOceanSurfaceMesh()
    {
        if (!m_device || ((!m_passes.oceanSurfaceRenderPass ||
            (!m_passes.oceanSurfaceRenderPass->HasMesh() && !m_passes.oceanSurfaceRenderPass->HasRipples())) &&
            !m_oceanSurfaceHeights.HasData())) {
            return;
        }
        WaitForGPU();
        // The pass stays in the graph and draws nothing without a mesh.
        if (m_passes.oceanSurfaceRenderPass) {
            m_passes.oceanSurfaceRenderPass->ReleaseMesh(*m_device);
            m_passes.oceanSurfaceRenderPass->ReleaseRipples(*m_device);
        }
        m_oceanSurfaceHeights.Release(*m_device);
    }

    void RenderEngine::FillWaterCausticsInputs(RenderPassLightingData& lighting) const
    {
        // WaterCausticsCB layout (WaterCaustics.hlsli): ripple (enabled, patch, patch2, res), taps (w1*s, w2*s,
        // caustic strength, max gain), heights (side, cell, origin x, origin z), absorption (rgb, depth fade).
        std::fill(std::begin(lighting.waterCausticsConstants), std::end(lighting.waterCausticsConstants), 0.0f);
        lighting.waterCausticsActive = false;
        if (!m_passes.oceanSurfaceRenderPass || !m_passes.oceanSurfaceRenderPass->HasMesh() || !m_oceanSurfaceHeights.HasData()) {
            return;
        }
        const OceanRippleParams& rp = m_passes.oceanSurfaceRenderPass->GetRippleParams();
        const RhiGpuAddress ripples = m_passes.oceanSurfaceRenderPass->CurrentRippleAddress();
        const RhiGpuAddress heights = m_oceanSurfaceHeights.CurrentAddress();
        if (!rp.enabled || !rp.causticEnabled || ripples == 0 || heights == 0) {
            return;
        }
        const OceanSurfaceShading& shading = m_passes.oceanSurfaceRenderPass->GetShading();
        float* c = lighting.waterCausticsConstants;
        c[0] = 1.0f;
        c[1] = rp.patchSize;
        c[2] = rp.patchSize * rp.secondScale;
        c[3] = static_cast<float>(m_passes.oceanSurfaceRenderPass->RippleResolution());
        c[4] = (1.0f - rp.secondWeight) * rp.strength;
        c[5] = rp.secondWeight * rp.strength;
        c[6] = rp.causticStrength;
        c[7] = rp.causticMaxGain;
        c[8] = static_cast<float>(m_oceanSurfaceHeights.Side());
        c[9] = m_oceanSurfaceHeights.CellSize();
        c[10] = m_oceanSurfaceHeights.OriginX();
        c[11] = m_oceanSurfaceHeights.OriginZ();
        for (int i = 0; i < 3; ++i) {
            c[12 + i] = rp.causticSunAbsorption ? shading.absorption[i] : 0.0f;
        }
        c[15] = rp.causticDepthFade;
        lighting.waterRippleGpu = ripples;
        lighting.waterHeightGpu = heights;
        lighting.waterCausticsActive = true;
    }

    void RenderEngine::FillUnderwaterInputs(RenderPassLightingData& lighting, const float* cameraPos) const
    {
        // Stage 4g-1: the camera is under the water when the ocean height above its xz is higher than the camera.
        lighting.cameraUnderwater = false;
        lighting.cameraWaterDepth = 0.0f;
        lighting.waterShading = nullptr;
        if (!cameraPos || !m_passes.oceanSurfaceRenderPass || !m_passes.oceanSurfaceRenderPass->HasMesh() ||
            !m_passes.underwaterRenderPass || !m_passes.underwaterRenderPass->GetSettings().enabled) {
            return;
        }
        float surface = 0.0f;
        if (!m_oceanSurfaceHeights.SampleHeight(cameraPos[0], cameraPos[2], surface) || surface <= cameraPos[1]) {
            return;
        }
        lighting.cameraUnderwater = true;
        lighting.cameraWaterDepth = surface - cameraPos[1];
        lighting.waterShading = &m_passes.oceanSurfaceRenderPass->GetShading();
    }

    bool RenderEngine::SetUnderwaterSettings(const UnderwaterSettings& settings)
    {
        if (!EnsureUnderwaterPasses()) {
            return false;
        }
        m_passes.underwaterRenderPass->SetSettings(settings);
        EnsureUnderwaterPassesInserted();
        return true;
    }

    UnderwaterSettings RenderEngine::GetUnderwaterSettings() const
    {
        return m_passes.underwaterRenderPass ? m_passes.underwaterRenderPass->GetSettings() : UnderwaterSettings{};
    }

    bool RenderEngine::SetFoamSpriteCapacity(uint32_t grainCapacity)
    {
        if (!m_device) {
            return false;
        }
        if (!m_passes.foamSpriteRenderPass) {
            m_passes.foamSpriteRenderPass = std::make_shared<FoamSpriteRenderPass>();
        }
        if (!m_passes.foamSpriteRenderPass->Initialize(*m_device)) {
            return false;
        }
        if (!m_passes.foamThicknessRenderPass) {
            m_passes.foamThicknessRenderPass = std::make_shared<FoamThicknessRenderPass>(m_passes.foamSpriteRenderPass);
        }
        WaitForGPU();
        if (!m_passes.foamSpriteRenderPass->SetCapacity(*m_device, grainCapacity)) {
            return false;
        }
        EnsureFoamSpritePassInserted();
        return true;
    }

    void RenderEngine::SetSsaoStability(const SsaoStabilitySettings& settings)
    {
        if (settings.temporal && !m_ssaoStability.temporal) {
            m_ssaoTemporalHistoryValid = false;
        }
        m_ssaoStability = settings;
        m_ssaoStability.temporalAlpha = (std::clamp)(m_ssaoStability.temporalAlpha, 0.01f, 1.0f);
        m_ssaoStability.blurDepthTolerance = (std::max)(m_ssaoStability.blurDepthTolerance, 1e-4f);
        m_ssaoStability.temporalDepthTolerance = (std::max)(m_ssaoStability.temporalDepthTolerance, 1e-4f);
        m_ssaoStability.minRadiusPixels = (std::max)(m_ssaoStability.minRadiusPixels, 0.0f);
        if (m_ssaoStability.temporal) {
            EnsureSsaoTemporalPassInserted();
        }
    }

    void RenderEngine::SetFoamThicknessComposite(const FoamThicknessSettings& settings)
    {
        if (!m_passes.foamSpriteRenderPass) {
            m_passes.foamSpriteRenderPass = std::make_shared<FoamSpriteRenderPass>();
        }
        // The thickness pass comes with SetFoamSpriteCapacity; without it the sprites must not read the target.
        FoamThicknessSettings applied = settings;
        applied.enabled = settings.enabled && m_passes.foamThicknessRenderPass != nullptr;
        m_passes.foamSpriteRenderPass->SetThicknessSettings(applied);
        EnsureFoamSpritePassInserted();
    }

    FoamThicknessSettings RenderEngine::GetFoamThicknessComposite() const
    {
        return m_passes.foamSpriteRenderPass ? m_passes.foamSpriteRenderPass->GetThicknessSettings() : FoamThicknessSettings{};
    }

    bool RenderEngine::IsFoamThicknessCompositeEnabled() const
    {
        return m_passes.foamSpriteRenderPass && m_passes.foamSpriteRenderPass->GetThicknessSettings().enabled;
    }

    bool RenderEngine::UpdateFoamSprites(const Vertex* vertices, size_t vertexCount, uint32_t liveGrains)
    {
        if (!m_device || !m_passes.foamSpriteRenderPass) {
            return false;
        }
        return m_passes.foamSpriteRenderPass->Update(*m_device, vertices, vertexCount, liveGrains, m_renderCallCounter);
    }

    bool RenderEngine::SetFireworkSpriteCapacity(uint32_t starCapacity)
    {
        if (!m_device) {
            return false;
        }
        if (!m_passes.fireworkSpriteRenderPass) {
            m_passes.fireworkSpriteRenderPass = std::make_shared<FireworkSpriteRenderPass>();
        }
        if (!m_passes.fireworkSpriteRenderPass->Initialize(*m_device)) {
            return false;
        }
        WaitForGPU();
        if (!m_passes.fireworkSpriteRenderPass->SetCapacity(*m_device, starCapacity)) {
            return false;
        }
        EnsureFireworkSpritePassInserted();
        return true;
    }

    uint32_t RenderEngine::GetFireworkSpriteCapacity() const
    {
        return m_passes.fireworkSpriteRenderPass ? m_passes.fireworkSpriteRenderPass->Capacity() : 0u;
    }

    bool RenderEngine::UpdateFireworkSprites(const Vertex* vertices, size_t vertexCount, uint32_t liveStars)
    {
        if (!m_device || !m_passes.fireworkSpriteRenderPass) {
            return false;
        }
        return m_passes.fireworkSpriteRenderPass->Update(*m_device, vertices, vertexCount, liveStars, m_renderCallCounter);
    }

    bool RenderEngine::SetGaussianSplats(const GaussianSplatData& data, std::string& error)
    {
        if (!m_device) {
            error = "no device";
            return false;
        }
        if (!m_passes.gaussianSplatRenderPass) {
            m_passes.gaussianSplatRenderPass = std::make_shared<GaussianSplatRenderPass>();
        }
        if (!m_passes.gaussianSplatRenderPass->Initialize(*m_device)) {
            error = "pipeline creation failed";
            return false;
        }
        WaitForGPU();
        if (!m_passes.gaussianSplatRenderPass->SetSplats(*m_device, data, error)) {
            return false;
        }
        EnsureGaussianSplatPassInserted();
        if (!HasRenderPass("GaussianSplats")) {
            // Kept uploaded: a later pass-sequence change that brings Particles / Skybox / Lighting back inserts it.
            error = "uploaded, but the pass graph has no Particles / Skybox / Lighting pass to draw after";
            return false;
        }
        return true;
    }

    void RenderEngine::ClearGaussianSplats()
    {
        if (!m_device || !m_passes.gaussianSplatRenderPass || !m_passes.gaussianSplatRenderPass->HasSplats()) {
            return;
        }
        WaitForGPU();
        m_passes.gaussianSplatRenderPass->Release(*m_device);
    }

    void RenderEngine::GetGaussianSplatStats(uint32_t& count, uint32_t& shDegree, double& uploadMs, double& lastSortMs,
                                             uint64_t& sorts) const
    {
        const GaussianSplatRenderPass::Stats stats =
            m_passes.gaussianSplatRenderPass ? m_passes.gaussianSplatRenderPass->GetStats() : GaussianSplatRenderPass::Stats{};
        count = stats.count;
        shDegree = stats.shDegree;
        uploadMs = stats.uploadMs;
        lastSortMs = stats.lastSortMs;
        sorts = stats.sorts;
    }

    void RenderEngine::ClearFoamSprites()
    {
        if (!m_device || !m_passes.foamSpriteRenderPass || !m_passes.foamSpriteRenderPass->HasCapacity()) {
            return;
        }
        WaitForGPU();
        m_passes.foamSpriteRenderPass->Release(*m_device);
    }

    bool RenderEngine::SetStaticMeshDrawIndexCount(size_t meshIndex, size_t indexCount)
    {
        if (indexCount > UINT32_MAX) {
            return false;
        }
        return m_meshBuffer.SetDrawIndexCount(meshIndex, static_cast<UINT>(indexCount));
    }

    bool RenderEngine::SetStaticMeshGpuGeometry(size_t meshIndex, RhiBufferHandle vertexBuffer, RhiBufferHandle indirectArgs)
    {
        return m_meshBuffer.SetGpuGeometry(meshIndex, vertexBuffer, indirectArgs);
    }

    void RenderEngine::ClearStaticMeshGpuGeometry(size_t meshIndex)
    {
        m_meshBuffer.ClearGpuGeometry(meshIndex);
    }

    Fluid::GpuIsoSurfaceExtractor* RenderEngine::GetSmokeSurfaceExtractor(std::string* outError)
    {
        if (m_smokeSurfaceGpu) {
            return m_smokeSurfaceGpu.get();
        }
        if (!m_device) {
            if (outError) *outError = "Renderer has no device";
            return nullptr;
        }
        // Capacity must match the smoke mesh the extractor's buffers are bound to (IsoSurfaceSceneMeshes
        // SMOKE_MAX_TRIANGLES; IsoSurfaceDynamicMesh holds 3 * capacity + 2 vertices).
        constexpr uint32_t kSmokeMaxTriangles = 65536;
        auto extractor = std::make_unique<Fluid::GpuIsoSurfaceExtractor>();
        std::string error;
        if (!extractor->Initialize(*m_device, kSmokeMaxTriangles, kSmokeMaxTriangles * 3 + 2, error)) {
            if (outError) *outError = error;
            return nullptr;
        }
        m_smokeSurfaceGpu = std::move(extractor);
        return m_smokeSurfaceGpu.get();
    }
}
