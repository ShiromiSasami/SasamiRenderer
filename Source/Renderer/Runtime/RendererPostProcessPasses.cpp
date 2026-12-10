// RendererPostProcessPasses.cpp
//
// Single responsibility: push this frame's settings into the screen-space post-process passes
// (light shafts, lens flare, FXAA, watercolor) and insert each pass into the pass registry whenever
// it is missing (first frame, and again after a render-node preset switch rebuilt the list).
//
// Configuring passes from settings is a different responsibility from importing render-graph
// resources, which is why it lives in its own file rather than being wedged between two
// resource imports as it used to be.
//
// The two are not disjoint in the state they touch: RendererFrameTargets.cpp and this file both
// reach into m_renderTargetPool. What keeps them independent is that this file's use of the pool
// is read-only -- a single GetBackBufferResource() -- and what it reads is the swap chain's back
// buffer, not any of the targets RendererFrameTargets.cpp's Ensure* calls allocate. It also never
// touches m_renderGraph. If this file ever starts calling an Ensure* of its own, or reads a
// target those imports allocate, that independence is gone; see the call site in
// RendererFrameGraph.cpp for the ordering consequence.

#include "Renderer/Runtime/Renderer.h"

#include <memory>
#include <string>
#include <string_view>

import Sasami.Common;
#include "Renderer/Passes/PostProcess/FxaaRenderPass.h"
#include "Renderer/Passes/PostProcess/LightShaftRenderPass.h"
#include "Renderer/Passes/PostProcess/LensFlareRenderPass.h"
#include "Renderer/Passes/PostProcess/WatercolorRenderPass.h"
#include "Renderer/Passes/PostProcess/DepthSplitRenderPass.h"

// windows.h (pulled in transitively by the D3D12 headers) defines min/max as macros. Same
// guard as RendererFrameGraph.cpp.
#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

namespace SasamiEngine::inline Renderer::Runtime
{
    void RenderEngine::ConfigurePostProcessPasses(UINT backIndex)
    {
        // EnsureAndImportFrameTargets() has already validated this back buffer for the frame;
        // the guard is here so this function is safe to read on its own.
        const auto* backBuffer = m_renderTargetPool.GetBackBufferResource(backIndex);
        if (!backBuffer) {
            return;
        }
        const UINT sceneColorW = static_cast<UINT>(m_viewport.Width);
        const UINT sceneColorH = static_cast<UINT>(m_viewport.Height);

        // Bloom runs inside ToneMapSceneColor rather than as a graph pass; its chain follows
        // SceneColor's size. Built only once it is turned on, so a default run allocates nothing.
        if (m_settings.bloomEnabled) {
            m_bloomRenderer.EnsureResources(*m_device,
                [this](UINT count, CpuDescriptorHandle& outCpu, GpuDescriptorHandle& outGpu) {
                    return m_srvAllocator.Allocate(count, outCpu, outGpu);
                },
                sceneColorW, sceneColorH);
        }
        // Auto exposure's meter is size independent (fixed tile grid); also built only once used.
        if (m_settings.autoExposure) {
            m_autoExposure.EnsureResources(*m_device);
        }

        // The four passes below copy and draw the back buffer, so they are sized at the output
        // resolution (m_outputWidth/Height), which differs from SceneColor when render.upscale < 1.
        //
        // Execution order in the "PostProcess" phase is PostProcess -> LightShaft -> LensFlare ->
        // Fxaa -> Watercolor. AddPassAfter inserts directly after its target, so each pass is
        // anchored to the one before it; anchoring all of them to "PostProcess" would reverse
        // the order of registration.
        //
        // Presence is checked against the registry every frame instead of a one-shot flag: a
        // render-node preset switch (UseToonRenderNodePreset / UseDefaultRenderNodePreset /
        // SetRenderNodePreset) rebuilds the pass list from the built-in sequence, which does not
        // contain these four, so a flag would keep them out for good after the first switch.
        // A failed insert (anchor missing, e.g. a custom preset without "PostProcess") is retried
        // each frame but logged only once until it succeeds again.
        const auto ensurePassAfter = [this](std::string_view anchorTag, const std::shared_ptr<IRenderPass>& pass,
                                            bool& failureLogged) {
            if (HasRenderPass(pass->Tag())) {
                return;
            }
            if (m_passRegistry.AddPassAfter(anchorTag, pass).IsValid()) {
                failureLogged = false;
                return;
            }
            if (!failureLogged) {
                std::string message = "Renderer::ConfigurePostProcessPasses: failed to insert ";
                message.append(pass->Tag());
                message += " after ";
                message.append(anchorTag);
                message += " (anchor pass not found).\n";
                DebugLog(message.c_str());
                failureLogged = true;
            }
        };

        // Before FXAA so the shafts are antialiased along with everything else
        // rather than being laid over an already-resolved image.
        static std::shared_ptr<LightShaftRenderPass> s_lightShaftPass = std::make_shared<LightShaftRenderPass>();
        static bool s_lightShaftInsertFailureLogged = false;
        ensurePassAfter("PostProcess", s_lightShaftPass, s_lightShaftInsertFailureLogged);
        s_lightShaftPass->SetEnabled(m_settings.lightShaftEnabled);
        s_lightShaftPass->SetIntensity(m_settings.lightShaftIntensity);
        s_lightShaftPass->SetBackBufferResource(backBuffer->Get());
        s_lightShaftPass->EnsureResources(*m_device,
                                          [this](UINT count, CpuDescriptorHandle& outCpu, GpuDescriptorHandle& outGpu) {
                                              return m_srvAllocator.Allocate(count, outCpu, outGpu);
                                          },
                                          m_outputWidth, m_outputHeight);

        // After the shafts so the flare's visibility probe sees them (a light already glowing
        // through god rays should flare too), and before FXAA so the ghost edges get resolved.
        static std::shared_ptr<LensFlareRenderPass> s_lensFlarePass = std::make_shared<LensFlareRenderPass>();
        static bool s_lensFlareInsertFailureLogged = false;
        ensurePassAfter("LightShaft", s_lensFlarePass, s_lensFlareInsertFailureLogged);
        s_lensFlarePass->SetEnabled(m_settings.lensFlareEnabled);
        s_lensFlarePass->SetIntensity(m_settings.lensFlareIntensity);
        s_lensFlarePass->SetBladeCount(m_settings.lensFlareBladeCount);
        s_lensFlarePass->SetRandomness(m_settings.lensFlareRandomness);
        s_lensFlarePass->SetMode(static_cast<LensFlareMode>(m_settings.lensFlareMode));
        s_lensFlarePass->SetBackBufferResource(backBuffer->Get());
        s_lensFlarePass->EnsureResources(*m_device,
                                         [this](UINT count, CpuDescriptorHandle& outCpu, GpuDescriptorHandle& outGpu) {
                                             return m_srvAllocator.Allocate(count, outCpu, outGpu);
                                         },
                                         m_outputWidth, m_outputHeight);

        static std::shared_ptr<FxaaRenderPass> s_fxaaPass = std::make_shared<FxaaRenderPass>();
        static bool s_fxaaInsertFailureLogged = false;
        ensurePassAfter("LensFlare", s_fxaaPass, s_fxaaInsertFailureLogged);
        s_fxaaPass->SetEnabled(m_settings.fxaaEnabled);
        s_fxaaPass->SetBackBufferResource(backBuffer->Get());
        s_fxaaPass->EnsureResources(*m_device,
                                    [this](UINT count, CpuDescriptorHandle& outCpu, GpuDescriptorHandle& outGpu) {
                                        return m_srvAllocator.Allocate(count, outCpu, outGpu);
                                    },
                                    m_outputWidth, m_outputHeight);

        // W1 watercolor. Goes after FXAA so it is the final look step and nothing smooths the
        // paper grain afterwards.
        static std::shared_ptr<WatercolorRenderPass> s_watercolorPass = std::make_shared<WatercolorRenderPass>();
        static bool s_watercolorInsertFailureLogged = false;
        ensurePassAfter("Fxaa", s_watercolorPass, s_watercolorInsertFailureLogged);
        s_watercolorPass->SetSettings(m_settings.watercolor);
        s_watercolorPass->SetBackBufferResource(backBuffer->Get());
        s_watercolorPass->EnsureResources(*m_device,
                                          [this](UINT count, CpuDescriptorHandle& outCpu, GpuDescriptorHandle& outGpu) {
                                              return m_srvAllocator.Allocate(count, outCpu, outGpu);
                                          },
                                          m_outputWidth, m_outputHeight);

        // Split view: after Watercolor, so the left side is the finished image.
        static std::shared_ptr<DepthSplitRenderPass> s_depthSplitPass = std::make_shared<DepthSplitRenderPass>();
        static bool s_depthSplitInsertFailureLogged = false;
        ensurePassAfter("Watercolor", s_depthSplitPass, s_depthSplitInsertFailureLogged);
        s_depthSplitPass->SetSettings(m_settings.depthSplitEnabled, m_settings.depthSplitView,
                                      m_settings.depthSplitPosition, m_settings.depthSplitRange,
                                      m_cameraState.GetNearClip(), m_cameraState.GetFarClip());
        s_depthSplitPass->SetBackBufferResource(backBuffer->Get());
    }
}
