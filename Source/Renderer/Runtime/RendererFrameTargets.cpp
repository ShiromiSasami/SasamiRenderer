// RendererFrameTargets.cpp
// Single responsibility: ensure this frame's render targets exist at the current viewport
// size and declare them (scene color, transmission copy, OIT, optional SSR, scene depth,
// GBuffer, SSAO, and the back buffer) to the render graph as external resources. This
// reserves and publishes resources but records no commands, which is why it is separate
// from RendererFrameGraph.cpp. m_renderGraph.Clear() stays with the caller because Render()
// owns the graph's per-frame lifecycle.
#include "Renderer/Runtime/RendererPasses.h"

#include <cstdint>

import Sasami.Common;

// windows.h (pulled in transitively by the D3D12 headers) defines min/max as macros. Same
// guard as RendererFrameGraph.cpp, kept so this file stays safe if std::min/std::max are
// ever used here.
#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

namespace SasamiEngine::inline Renderer::Runtime
{
    namespace
    {
        RhiCpuDescriptorHandle ToRhi(CpuDescriptorHandle handle) { return { static_cast<uint64_t>(handle.ptr) }; }
        RhiGpuDescriptorHandle ToRhi(GpuDescriptorHandle handle) { return { static_cast<uint64_t>(handle.ptr) }; }

        // A pool texture that starts and ends the frame as a shader read. They are created
        // through the RHI as ShaderResource (NON_PIXEL|PIXEL on DX12); declaring a pixel-only
        // read here made the graph's first barrier on each claim a Before state it had never
        // held (the debug layer's id=527, once per imported target). nativeResource covers
        // textures the pool had to create without the RHI (no handle).
        ExternalRenderGraphResourceDesc ShaderReadTargetDesc(Resource& texture, RhiTextureHandle handle)
        {
            ExternalRenderGraphResourceDesc desc{};
            desc.rhiResource = handle;
            desc.nativeResource = texture.Get();
            desc.rhiInitialState = RhiResourceState::ShaderResource;
            desc.rhiFinalState = RhiResourceState::ShaderResource;
            desc.transitionToFinalState = true;
            return desc;
        }
    }

    bool RenderEngine::EnsureAndImportFrameTargets(UINT backIndex)
    {
        if (m_passes.ssaoTemporalRenderPass) {
            m_passes.ssaoTemporalRenderPass->SetActive(false);   // re-enabled below once its targets are imported
        }
        SetContactShadowMaskActive(false);
        SetLightmapScreenActive(false);
        SetSubsurfaceActive(false);
        m_runtimeAoBentNormalActiveThisFrame = false;
        m_lightSystem.SetRuntimeAoBentNormalActive(false);
        TickVolumetricCloudNoise();
        if (m_passes.toonEdgeRenderPass) {
            m_passes.toonEdgeRenderPass->SetActive(m_settings.renderPathMode == RenderPathMode::Raster &&
                (m_lightSystem.GetToonEdgeSettings().mode != LightSystem::ToonOutlineMode::Hull ||
                 m_lightSystem.GetStylizedPbrSettings().outline));
        }
        const auto* backBuffer = m_renderTargetPool.GetBackBufferResource(backIndex);
        if (!backBuffer || !m_renderTargetPool.GetDepth().IsValid() || !m_renderTargetPool.GetDepthDsv().ptr) {
            return false;
        }
        const UINT sceneColorW = static_cast<UINT>(m_viewport.Width);
        const UINT sceneColorH = static_cast<UINT>(m_viewport.Height);
        if (!m_renderTargetPool.EnsureSceneColor(*m_device, sceneColorW, sceneColorH) ||
            !m_renderTargetPool.GetSceneColorTexture().IsValid()) {
            return false;
        }
        if (!m_renderTargetPool.EnsureTransmissionSceneColorCopy(*m_device, sceneColorW, sceneColorH)) {
            return false;
        }
        if (!m_renderTargetPool.EnsureTransparentBackfaceDistance(*m_device, sceneColorW, sceneColorH)) {
            return false;
        }
        if (!m_renderTargetPool.EnsureTransparentOit(*m_device, sceneColorW, sceneColorH)) {
            return false;
        }
        if (IsFoamThicknessCompositeEnabled() &&
            !m_renderTargetPool.EnsureFoamThickness(*m_device, sceneColorW, sceneColorH)) {
            return false;
        }
        // This predicate decides whether to *allocate* the SSR render targets, whereas the
        // same-named predicate in Renderer.cpp decides whether to *execute* the SSR pass. It
        // intentionally omits IsValid() checks on the SSR targets themselves: this is the code
        // that creates them, so requiring them to already be valid would mean they could never
        // be created. When software ray traced reflections take over the frame, the SSR targets
        // are unused, so skip allocating them to avoid wasting VRAM.
        const bool softwareRayTracedReflectionsActive =
            (m_settings.renderPathMode == RenderPathMode::Raster) &&
            m_settings.rasterSoftwareRayTracedReflectionEnabled &&
            m_renderTargetPool.GetSWRTReflectionTexture().IsValid();
        const bool needsScreenSpaceReflectionTargets =
            (m_settings.renderPathMode == RenderPathMode::Raster) &&
            m_settings.rasterScreenSpaceReflectionEnabled &&
            !softwareRayTracedReflectionsActive;
        if (needsScreenSpaceReflectionTargets &&
            !m_renderTargetPool.EnsureScreenSpaceReflection(*m_device, sceneColorW, sceneColorH)) {
            DebugLog("Renderer::Render: failed to prepare screen-space reflection resources. Disabling SSR for this frame.\n");
        }

        ExternalRenderGraphResourceDesc sceneColorDesc = ShaderReadTargetDesc(
            m_renderTargetPool.GetSceneColorTexture(), m_renderTargetPool.GetSceneColorHandle());
        sceneColorDesc.rhiRtv = ToRhi(m_renderTargetPool.GetSceneColorRtv());
        sceneColorDesc.clearColorOnFirstUse = true;
        sceneColorDesc.clearColor[0] = 0.2f;
        sceneColorDesc.clearColor[1] = 0.2f;
        sceneColorDesc.clearColor[2] = 0.2f;
        sceneColorDesc.clearColor[3] = 1.0f;
        m_renderGraph.ImportExternalResource("SceneColor", sceneColorDesc);

        if (m_renderTargetPool.GetTransmissionSceneColorCopyTexture().IsValid()) {
            // Import TransmissionSceneColor so the graph's Read("TransmissionSceneColor")
            // (TransparentCompositeRenderPass) actually transitions it instead of being a
            // no-op dependency edge. TransparentSceneColorCopyRenderPass still writes it via
            // a manual CopyResource (CopySceneColorForTransmission) that already restores
            // PIXEL_SHADER_RESOURCE afterward, so this import never needs to issue its own
            // barrier -- it just lets the graph's bookkeeping agree with reality.
            ExternalRenderGraphResourceDesc transmissionSceneColorDesc = ShaderReadTargetDesc(
                m_renderTargetPool.GetTransmissionSceneColorCopyTexture(),
                m_renderTargetPool.GetTransmissionSceneColorCopyHandle());
            transmissionSceneColorDesc.rhiSrv = ToRhi(m_renderTargetPool.GetTransmissionSceneColorCopySrv());
            m_renderGraph.ImportExternalResource("TransmissionSceneColor", transmissionSceneColorDesc);
        }

        if (m_renderTargetPool.GetSSRSceneColorCopyTexture().IsValid() &&
            m_renderTargetPool.GetSSRReflectionTexture().IsValid()) {
            ExternalRenderGraphResourceDesc ssrSceneColorCopyDesc = ShaderReadTargetDesc(
                m_renderTargetPool.GetSSRSceneColorCopyTexture(), m_renderTargetPool.GetSSRSceneColorCopyHandle());
            ssrSceneColorCopyDesc.rhiSrv = ToRhi(m_renderTargetPool.GetSSRSceneColorCopySrv());
            m_renderGraph.ImportExternalResource("SSRSceneColorCopy", ssrSceneColorCopyDesc);

            ExternalRenderGraphResourceDesc ssrReflectionDesc = ShaderReadTargetDesc(
                m_renderTargetPool.GetSSRReflectionTexture(), m_renderTargetPool.GetSSRReflectionHandle());
            ssrReflectionDesc.rhiSrv = ToRhi(m_renderTargetPool.GetSSRReflectionSrv());
            m_renderGraph.ImportExternalResource("SSRReflection", ssrReflectionDesc);
        }
        // DX12 debt: the swap-chain buffer (or the editor's view output) has no RHI handle,
        // so the graph barriers it through nativeResource.

        ExternalRenderGraphResourceDesc backBufferDesc{};
        backBufferDesc.nativeResource = backBuffer->Get();
        backBufferDesc.rhiInitialState = RhiResourceState::Present;
        backBufferDesc.rhiFinalState = RhiResourceState::Present;
        backBufferDesc.transitionToFinalState = true;
        backBufferDesc.rhiRtv = ToRhi(m_renderTargetPool.GetBackBufferRtv(backIndex));
        backBufferDesc.clearColorOnFirstUse = false;
        m_renderGraph.ImportExternalResource("BackBuffer", backBufferDesc);

        ExternalRenderGraphResourceDesc sceneDepthDesc{};
        sceneDepthDesc.rhiResource = m_renderTargetPool.GetDepthHandle();
        sceneDepthDesc.nativeResource = m_renderTargetPool.GetDepth().Get();
        sceneDepthDesc.rhiInitialState = RhiResourceState::DepthWrite;
        sceneDepthDesc.rhiFinalState = RhiResourceState::DepthWrite;
        sceneDepthDesc.transitionToFinalState = true;
        sceneDepthDesc.rhiDsv = ToRhi(m_renderTargetPool.GetDepthDsv());
        sceneDepthDesc.rhiReadOnlyDsv = ToRhi(m_renderTargetPool.GetDepthReadOnlyDsv());
        sceneDepthDesc.clearDepthOnFirstUse = true;
        sceneDepthDesc.clearDepth = 0.0f; // Reverse-Z: far plane clears to 0.0, near plane is 1.0
        sceneDepthDesc.clearStencil = 0;
        m_renderGraph.ImportExternalResource("SceneDepth", sceneDepthDesc);

        ExternalRenderGraphResourceDesc transparentBackfaceDistanceDesc = ShaderReadTargetDesc(
            m_renderTargetPool.GetTransparentBackfaceDistanceTexture(),
            m_renderTargetPool.GetTransparentBackfaceDistanceHandle());
        transparentBackfaceDistanceDesc.rhiRtv = ToRhi(m_renderTargetPool.GetTransparentBackfaceDistanceRtv());
        transparentBackfaceDistanceDesc.rhiSrv = ToRhi(m_renderTargetPool.GetTransparentBackfaceDistanceSrv());
        transparentBackfaceDistanceDesc.clearColorOnFirstUse = true;
        m_renderGraph.ImportExternalResource("TransparentBackfaceDistance", transparentBackfaceDistanceDesc);

        if (m_renderTargetPool.GetFoamThicknessTexture().IsValid()) {
            ExternalRenderGraphResourceDesc foamThicknessDesc = ShaderReadTargetDesc(
                m_renderTargetPool.GetFoamThicknessTexture(), m_renderTargetPool.GetFoamThicknessHandle());
            foamThicknessDesc.rhiRtv = ToRhi(m_renderTargetPool.GetFoamThicknessRtv());
            foamThicknessDesc.rhiSrv = ToRhi(m_renderTargetPool.GetFoamThicknessSrv());
            foamThicknessDesc.clearColorOnFirstUse = true;
            m_renderGraph.ImportExternalResource("FoamThickness", foamThicknessDesc);
        }

        ExternalRenderGraphResourceDesc transparentOitAccumDesc = ShaderReadTargetDesc(
            m_renderTargetPool.GetTransparentOitAccumTexture(), m_renderTargetPool.GetTransparentOitAccumHandle());
        transparentOitAccumDesc.rhiRtv = ToRhi(m_renderTargetPool.GetTransparentOitAccumRtv());
        transparentOitAccumDesc.rhiSrv = ToRhi(m_renderTargetPool.GetTransparentOitAccumSrv());
        transparentOitAccumDesc.clearColorOnFirstUse = true;
        m_renderGraph.ImportExternalResource("TransparentOitAccum", transparentOitAccumDesc);

        ExternalRenderGraphResourceDesc transparentOitRevealageDesc = ShaderReadTargetDesc(
            m_renderTargetPool.GetTransparentOitRevealageTexture(),
            m_renderTargetPool.GetTransparentOitRevealageHandle());
        transparentOitRevealageDesc.rhiRtv = ToRhi(m_renderTargetPool.GetTransparentOitRevealageRtv());
        transparentOitRevealageDesc.rhiSrv = ToRhi(m_renderTargetPool.GetTransparentOitRevealageSrv());
        transparentOitRevealageDesc.clearColorOnFirstUse = true;
        transparentOitRevealageDesc.clearColor[0] = 1.0f;
        transparentOitRevealageDesc.clearColor[1] = 1.0f;
        transparentOitRevealageDesc.clearColor[2] = 1.0f;
        transparentOitRevealageDesc.clearColor[3] = 1.0f;
        m_renderGraph.ImportExternalResource("TransparentOitRevealage", transparentOitRevealageDesc);

        // Import GBuffer resources so GBufferRenderPass can bind them as MRTs.
        const UINT gbufferW = static_cast<UINT>(m_viewport.Width);
        const UINT gbufferH = static_cast<UINT>(m_viewport.Height);
        m_renderTargetPool.EnsureGBuffer(*m_device, gbufferW, gbufferH);
        if (m_renderTargetPool.GetGBufferAlbedo().IsValid()) {
            const auto importGBuffer = [&](const char* name, Resource& res, RhiTextureHandle handle,
                                           CpuDescriptorHandle rtv, GpuDescriptorHandle srv) {
                ExternalRenderGraphResourceDesc d = ShaderReadTargetDesc(res, handle);
                d.rhiRtv = ToRhi(rtv);
                d.rhiSrv = ToRhi(srv);
                d.clearColorOnFirstUse = true;
                // clearColor defaults to 0,0,0,0
                m_renderGraph.ImportExternalResource(name, d);
            };
            importGBuffer("GBufferAlbedo",   m_renderTargetPool.GetGBufferAlbedo(),   m_renderTargetPool.GetGBufferAlbedoHandle(),   m_renderTargetPool.GetGBufferAlbedoRtv(),   m_renderTargetPool.GetGBufferAlbedoSrv());
            importGBuffer("GBufferNormal",   m_renderTargetPool.GetGBufferNormal(),   m_renderTargetPool.GetGBufferNormalHandle(),   m_renderTargetPool.GetGBufferNormalRtv(),   m_renderTargetPool.GetGBufferNormalSrv());
            importGBuffer("GBufferMaterial", m_renderTargetPool.GetGBufferMaterial(), m_renderTargetPool.GetGBufferMaterialHandle(), m_renderTargetPool.GetGBufferMaterialRtv(), m_renderTargetPool.GetGBufferMaterialSrv());
            importGBuffer("GBufferEmissive", m_renderTargetPool.GetGBufferEmissive(), m_renderTargetPool.GetGBufferEmissiveHandle(), m_renderTargetPool.GetGBufferEmissiveRtv(), m_renderTargetPool.GetGBufferEmissiveSrv());
            importGBuffer("GBufferSpecularWorkflow", m_renderTargetPool.GetGBufferSpecularWorkflow(), m_renderTargetPool.GetGBufferSpecularWorkflowHandle(), m_renderTargetPool.GetGBufferSpecularWorkflowRtv(), m_renderTargetPool.GetGBufferSpecularWorkflowSrv());

            // Import SSAO / SSAOBlur so the graph owns their RTV<->SRV transitions instead of
            // hand-written barriers in SSAORenderPass.
            if (m_renderTargetPool.GetSSAOTexture().IsValid()) {
                importGBuffer("SSAO", m_renderTargetPool.GetSSAOTexture(), m_renderTargetPool.GetSSAOHandle(), m_renderTargetPool.GetSSAORtv(), m_renderTargetPool.GetSSAOSrv());
            }
            if (m_renderTargetPool.GetSSAOBlurTexture().IsValid()) {
                importGBuffer("SSAOBlur", m_renderTargetPool.GetSSAOBlurTexture(), m_renderTargetPool.GetSSAOBlurHandle(), m_renderTargetPool.GetSSAOBlurRtv(), m_renderTargetPool.GetSSAOBlurSrv());
            }

            // SSAO temporal accumulation: the two history targets swap roles every frame. Neither is cleared:
            // the history must survive, and the pass writes every pixel of the other.
            m_ssaoTemporalActiveThisFrame = false;
            if (m_ssaoStability.temporal && HasRenderPass("SSAOTemporal") &&
                m_renderTargetPool.GetSSAOBlurTexture().IsValid() &&
                GetEffectiveAmbientOcclusionMode() != RendererEnums::AmbientOcclusionMode::MaterialOnly &&
                GetEffectiveAmbientOcclusionMode() != RendererEnums::AmbientOcclusionMode::RayTracedAOOnly &&
                m_settings.runtimeAoMethod != RendererEnums::RuntimeAmbientOcclusionMethod::RayTraced) {
                const bool hadTargets = m_renderTargetPool.HasSSAOTemporal();
                if (m_renderTargetPool.EnsureSSAOTemporal(*m_device, m_renderTargetPool.GetSSAOWidth(),
                                                          m_renderTargetPool.GetSSAOHeight())) {
                    if (!hadTargets) {
                        m_ssaoTemporalHistoryValid = false;
                    }
                    m_ssaoTemporalWriteIndex ^= 1u;
                    const auto importTemporal = [&](const char* name, uint32_t index) {
                        ExternalRenderGraphResourceDesc d = ShaderReadTargetDesc(
                            m_renderTargetPool.GetSSAOTemporalTexture(index),
                            m_renderTargetPool.GetSSAOTemporalHandle(index));
                        d.rhiRtv = ToRhi(m_renderTargetPool.GetSSAOTemporalRtv(index));
                        d.rhiSrv = ToRhi(m_renderTargetPool.GetSSAOTemporalSrv(index));
                        m_renderGraph.ImportExternalResource(name, d);
                    };
                    importTemporal("SSAOTemporal", m_ssaoTemporalWriteIndex);
                    importTemporal("SSAOTemporalHistory", m_ssaoTemporalWriteIndex ^ 1u);
                    m_ssaoTemporalActiveThisFrame = true;
                }
            } else {
                m_ssaoTemporalHistoryValid = false;
            }
            if (m_passes.ssaoTemporalRenderPass) {
                m_passes.ssaoTemporalRenderPass->SetActive(m_ssaoTemporalActiveThisFrame);
            }

            // GTAO bent normal (H4c): the SSAO pass writes it to .gba of SSAO / SSAOBlur, which DeferredLighting
            // reads at t9. The temporal pass keeps only .r (its .g is a distance), so not with temporal on.
            const RendererEnums::AmbientOcclusionMode aoMode = GetEffectiveAmbientOcclusionMode();
            if (m_settings.runtimeAoGtaoBentNormal && !m_ssaoTemporalActiveThisFrame &&
                RendererEnums::IsGtaoOrCortao(m_settings.runtimeAoMethod) &&
                (aoMode == RendererEnums::AmbientOcclusionMode::RuntimeAOOnly ||
                 aoMode == RendererEnums::AmbientOcclusionMode::Hybrid) &&
                m_renderTargetPool.GetSSAOBlurTexture().IsValid()) {
                m_runtimeAoBentNormalActiveThisFrame = true;
                m_lightSystem.SetRuntimeAoBentNormalActive(true);
            }

            // Contact shadow mask + blur. Not cleared: the mask pass writes every pixel.
            if (m_contactShadowBlurEnabled && m_settings.renderPathMode == RenderPathMode::Raster &&
                HasRenderPass("ContactShadowMask") &&
                m_renderTargetPool.EnsureContactShadow(*m_device, sceneColorW, sceneColorH)) {
                static constexpr const char* names[RenderTargetPool::CONTACT_SHADOW_TARGET_COUNT] = {
                    "ContactShadowRaw", "ContactShadowBlurTemp", "ContactShadow" };
                for (uint32_t i = 0; i < RenderTargetPool::CONTACT_SHADOW_TARGET_COUNT; ++i) {
                    ExternalRenderGraphResourceDesc d = ShaderReadTargetDesc(
                        m_renderTargetPool.GetContactShadowTexture(i), m_renderTargetPool.GetContactShadowHandle(i));
                    d.rhiRtv = ToRhi(m_renderTargetPool.GetContactShadowRtv(i));
                    d.rhiSrv = ToRhi(m_renderTargetPool.GetContactShadowSrv(i));
                    m_renderGraph.ImportExternalResource(names[i], d);
                }
                SetContactShadowMaskActive(true);
            }

            // Lightmap L2 screen resolve, cleared to 0 (A = 0: no lightmap at that pixel).
            if (m_lightmapMode != 0u && m_settings.renderPathMode == RenderPathMode::Raster &&
                m_passes.lightmapResolveRenderPass && m_passes.lightmapResolveRenderPass->HasData() &&
                HasRenderPass("LightmapResolve") &&
                m_renderTargetPool.EnsureLightmapScreen(*m_device, sceneColorW, sceneColorH)) {
                ExternalRenderGraphResourceDesc d = ShaderReadTargetDesc(
                    m_renderTargetPool.GetLightmapScreenTexture(), m_renderTargetPool.GetLightmapScreenHandle());
                d.rhiRtv = ToRhi(m_renderTargetPool.GetLightmapScreenRtv());
                d.rhiSrv = ToRhi(m_renderTargetPool.GetLightmapScreenSrv());
                d.clearColorOnFirstUse = true;
                m_renderGraph.ImportExternalResource("LightmapScreen", d);
                SetLightmapScreenActive(true);
            }

            // Screen-space subsurface scattering: lighting splits the diffuse of Subsurface pixels into
            // "SubsurfaceDiffuse", BlurH -> "SubsurfaceBlurTemp", BlurV adds it back onto SceneColor. Final lit
            // view only (the term views run the one-target lighting PSO). Not cleared: PSMainSubsurface writes
            // every pixel and BlurH reads only what it wrote.
            if (m_subsurfaceEnabled && m_settings.renderPathMode == RenderPathMode::Raster &&
                m_settings.gBufferDebugView == RendererEnums::GBufferDebugView::FinalLit &&
                HasRenderPass("SubsurfaceBlurH") &&
                m_renderTargetPool.EnsureSubsurface(*m_device, sceneColorW, sceneColorH)) {
                static constexpr const char* names[RenderTargetPool::SUBSURFACE_TARGET_COUNT] = {
                    "SubsurfaceDiffuse", "SubsurfaceBlurTemp" };
                for (uint32_t i = 0; i < RenderTargetPool::SUBSURFACE_TARGET_COUNT; ++i) {
                    ExternalRenderGraphResourceDesc d = ShaderReadTargetDesc(
                        m_renderTargetPool.GetSubsurfaceTexture(i), m_renderTargetPool.GetSubsurfaceHandle(i));
                    d.rhiRtv = ToRhi(m_renderTargetPool.GetSubsurfaceRtv(i));
                    d.rhiSrv = ToRhi(m_renderTargetPool.GetSubsurfaceSrv(i));
                    m_renderGraph.ImportExternalResource(names[i], d);
                }
                SetSubsurfaceActive(true);
            }
        }

        return true;
    }
}
