// RendererPassSequence.cpp
// Which passes exist and in what order: node and pass registration, the render-node presets, and
// the Ensure*PassInserted / Reinsert* calls that add an optional pass at the right point once its
// feature is switched on.
//
// Split from Renderer.cpp because it edits the pass list rather than executing it -- these run in
// response to a setting changing, never inside a frame.
#include "Renderer/Runtime/RendererPasses.h"
#include "Renderer/Passes/Debug/DebugProbeGridRenderPass.h"
#include "Foundation/Tools/DebugOutput.h"

#include <memory>
#include <vector>

namespace SasamiEngine::Render
{
    Renderer::NodeHandle Renderer::AddNode(const std::shared_ptr<IRenderNode>& renderNode)
    {
        return m_passRegistry.AddNode(renderNode);
    }

    void Renderer::SetRenderNodePreset(std::shared_ptr<IRenderNode> renderNode)
    {
        m_passRegistry.SetRenderNodePreset(std::move(renderNode));
    }

    void Renderer::UseDefaultRenderNodePreset()
    {
        m_passRegistry.UseDefaultRenderNodePreset();
        EnsureDebugProbeGridPassInserted();
        EnsureFluidSurfacePassInserted();
        EnsureParticlePassInserted();
        EnsureVolumetricCloudPassInserted();
        EnsureMeshShaderPassInserted();
        EnsureCrowdPassInserted();
        EnsureWireframeOverlayPassInserted();
        EnsureSsaoTemporalPassInserted();
        EnsureSwrtAmbientOcclusionPassInserted();
        EnsureContactShadowPassesInserted();
        EnsureVolumetricFogPassInserted();
        EnsureOceanSurfacePassInserted();
        EnsureFoamSpritePassInserted();
        EnsureUnderwaterPassesInserted();
    }

    void Renderer::UseToonRenderNodePreset()
    {
        m_passRegistry.UseToonRenderNodePreset();
        // The outline pass pushes vertices along smoothed normals (vertex stream 1); build them from now on.
        m_sceneSubmitter.SetBuildOutlineNormals(true);
        EnsureToonEdgePassInserted();
        // Same follow-up insertions as the default preset: this preset differs only by the
        // outline pass, so omitting these would silently drop the probe grid, fluid, particle
        // and cloud passes for any app that picks the toon path.
        EnsureDebugProbeGridPassInserted();
        EnsureFluidSurfacePassInserted();
        EnsureParticlePassInserted();
        EnsureVolumetricCloudPassInserted();
        EnsureMeshShaderPassInserted();
        EnsureCrowdPassInserted();
        EnsureWireframeOverlayPassInserted();
        EnsureSsaoTemporalPassInserted();
        EnsureSwrtAmbientOcclusionPassInserted();
        EnsureContactShadowPassesInserted();
        EnsureVolumetricFogPassInserted();
        EnsureOceanSurfacePassInserted();
        EnsureFoamSpritePassInserted();
        EnsureUnderwaterPassesInserted();
    }

    Renderer::PassHandle Renderer::AddPass(const std::shared_ptr<IRenderPass>& renderPass)
    {
        return m_passRegistry.AddPass(renderPass);
    }

    Renderer::PassHandle Renderer::AddPassBefore(std::string_view targetTag, const std::shared_ptr<IRenderPass>& renderPass)
    {
        return m_passRegistry.AddPassBefore(targetTag, renderPass);
    }

    Renderer::PassHandle Renderer::AddPassAfter(std::string_view targetTag, const std::shared_ptr<IRenderPass>& renderPass)
    {
        return m_passRegistry.AddPassAfter(targetTag, renderPass);
    }

    bool Renderer::ReplacePass(std::string_view targetTag, const std::shared_ptr<IRenderPass>& renderPass)
    {
        return m_passRegistry.ReplacePass(targetTag, renderPass);
    }

    bool Renderer::HasRenderPass(std::string_view tag) const
    {
        const auto& passes = m_passRegistry.GetPasses();
        return std::any_of(passes.begin(), passes.end(),
                           [tag](const std::shared_ptr<IRenderPass>& pass) {
                               return pass && pass->Tag() == tag;
                           });
    }

    void Renderer::EnsureVolumetricCloudPassInserted()
    {
        if (!m_volumetricCloudRenderPass ||
            !m_settings.volumetricCloudEnabled ||
            HasRenderPass("VolumetricCloud")) {
            return;
        }

        m_volumetricCloudRenderPass->SetEnabled(true);
        if (AddPassAfter("Skybox", m_volumetricCloudRenderPass).IsValid()) return;
        if (AddPassAfter("ProceduralSky", m_volumetricCloudRenderPass).IsValid()) return;
        if (AddPassAfter("Lighting", m_volumetricCloudRenderPass).IsValid()) return;
        AddPass(m_volumetricCloudRenderPass);
    }

    void Renderer::EnsureMeshShaderPassInserted()
    {
        if (!m_meshShaderRenderPass ||
            !m_pipelineStateCache.GetMeshShaderPipelineState().Get() ||
            !m_pipelineStateCache.GetMeshShaderRootSignature().Get() ||
            HasRenderPass("MeshShader")) {
            return;
        }

        AddPassAfter("OpaqueGBuffer", m_meshShaderRenderPass);
    }

    void Renderer::EnsureCrowdPassInserted()
    {
        if (!m_crowdRenderPass ||
            !m_crowdRenderPass->IsInitialized() ||
            HasRenderPass("Crowd")) {
            return;
        }

        if (HasRenderPass("MeshShader") && AddPassAfter("MeshShader", m_crowdRenderPass).IsValid()) return;
        AddPassAfter("OpaqueGBuffer", m_crowdRenderPass);
    }

    void Renderer::EnsureToonEdgePassInserted()
    {
        // Right after the inverted hull; the pass declares nothing unless toon.outline mode= asks for it.
        if (!m_toonEdgeRenderPass || HasRenderPass("ToonEdge") || !HasRenderPass("ToonOutline")) {
            return;
        }
        if (!AddPassAfter("ToonOutline", m_toonEdgeRenderPass).IsValid()) {
            DebugLog("Renderer::EnsureToonEdgePassInserted: insertion after ToonOutline failed.\n");
        }
    }

    void Renderer::EnsureVolumetricFogPassInserted()
    {
        // Always inserted (it declares nothing while disabled). After the sky so sky pixels get the
        // haze too; the cloud pass inserts itself right after "Skybox", i.e. before the fog.
        if (!m_volumetricFogRenderPass || HasRenderPass("VolumetricFog")) {
            return;
        }
        if (AddPassAfter("Skybox", m_volumetricFogRenderPass).IsValid()) return;
        if (AddPassAfter("ProceduralSky", m_volumetricFogRenderPass).IsValid()) return;
        if (!AddPassAfter("Lighting", m_volumetricFogRenderPass).IsValid()) {
            DebugLog("Renderer::EnsureVolumetricFogPassInserted: no Skybox/ProceduralSky/Lighting pass.\n");
        }
    }

    void Renderer::EnsureContactShadowPassesInserted()
    {
        // Always inserted (each pass declares nothing while inactive), so `render.contactshadow blur`
        // needs no reinsertion. Mask, BlurH, BlurV run in that order right before Lighting.
        if (!HasRenderPass("Lighting")) {
            return;
        }
        for (const auto& pass : m_contactShadowRenderPasses) {
            if (!pass || HasRenderPass(pass->Tag())) {
                continue;
            }
            if (!AddPassBefore("Lighting", pass).IsValid()) {
                DebugLog("Renderer::EnsureContactShadowPassesInserted: insertion before Lighting failed.\n");
            }
        }
    }

    void Renderer::EnsureSwrtAmbientOcclusionPassInserted()
    {
        // Always inserted; it does nothing while the renderer leaves its service empty. Before the
        // contact shadow passes so it sits right after the GBuffer/SSAO work.
        if (!m_swrtAmbientOcclusionRenderPass || HasRenderPass("SwrtAmbientOcclusion") || !HasRenderPass("Lighting")) {
            return;
        }
        if (!AddPassBefore("Lighting", m_swrtAmbientOcclusionRenderPass).IsValid()) {
            DebugLog("Renderer::EnsureSwrtAmbientOcclusionPassInserted: insertion before Lighting failed.\n");
        }
    }

    void Renderer::EnsureSsaoTemporalPassInserted()
    {
        // Inserted only once temporal accumulation is turned on; it declares the SSAOTemporal targets.
        if (!m_ssaoTemporalRenderPass || !m_ssaoStability.temporal || HasRenderPass("SSAOTemporal") ||
            !HasRenderPass("SSAOBlur")) {
            return;
        }
        if (!AddPassAfter("SSAOBlur", m_ssaoTemporalRenderPass).IsValid()) {
            DebugLog("Renderer::EnsureSsaoTemporalPassInserted: insertion after SSAOBlur failed.\n");
        }
    }

    void Renderer::EnsureWireframeOverlayPassInserted()
    {
        // Inserted only while enabled, so a renderer that never turns it on keeps its graph as is.
        if (!m_wireframeOverlayRenderPass ||
            !m_wireframeOverlayRenderPass->IsEnabled() ||
            HasRenderPass("WireframeOverlay")) {
            return;
        }

        // Before tone mapping, so the edges land in HDR SceneColor next to the lit image.
        if (HasRenderPass("PostProcess") && AddPassBefore("PostProcess", m_wireframeOverlayRenderPass).IsValid()) return;
        AddPass(m_wireframeOverlayRenderPass);
    }

    bool Renderer::EnsureOceanSurfacePass()
    {
        if (m_oceanSurfaceRenderPass) {
            return m_oceanSurfaceRenderPass->IsInitialized();
        }
        if (!m_device) {
            return false;
        }
        m_oceanSurfaceRenderPass = std::make_shared<OceanSurfaceRenderPass>();
        if (!m_oceanSurfaceRenderPass->Initialize(*m_device)) {
            DebugLog("Renderer::EnsureOceanSurfacePass: OceanSurfaceRenderPass initialization failed.\n");
            return false;
        }
        return true;
    }

    void Renderer::EnsureOceanSurfacePassInserted()
    {
        // Inserted only once a mesh is set, so other apps keep their graph as is.
        if (!m_oceanSurfaceRenderPass ||
            !m_oceanSurfaceRenderPass->HasMesh() ||
            HasRenderPass("OceanSurface")) {
            return;
        }
        // Right after the heightfield water: FluidBackdropCopy snapshots SceneColor before "FluidSurface",
        // and the ocean refracts that snapshot. Never after PostProcess (DependsOnPrevious in the Scene phase
        // would make a cycle with the phase order).
        if (AddPassAfter("FluidSurface", m_oceanSurfaceRenderPass).IsValid()) {
            EnsureFoamSpritePassInserted();
        EnsureUnderwaterPassesInserted();
            return;
        }
        DebugLog("Renderer::EnsureOceanSurfacePassInserted: no FluidSurface pass; the ocean is not drawn.\n");
    }

    bool Renderer::EnsureUnderwaterPasses()
    {
        if (m_underwaterRenderPass) {
            return m_underwaterRenderPass->IsInitialized();
        }
        if (!m_device) {
            return false;
        }
        m_underwaterRenderPass = std::make_shared<UnderwaterRenderPass>();
        m_underwaterBackdropCopyRenderPass = std::make_shared<UnderwaterBackdropCopyRenderPass>();
        if (!m_underwaterRenderPass->Initialize(*m_device)) {
            DebugLog("Renderer::EnsureUnderwaterPasses: UnderwaterRenderPass initialization failed.\n");
            return false;
        }
        return true;
    }

    void Renderer::EnsureUnderwaterPassesInserted()
    {
        if (!m_underwaterRenderPass || !m_underwaterRenderPass->IsInitialized() || HasRenderPass("Underwater")) {
            return;
        }
        // Over everything the ocean pass family drew (sea, then foam sprites), still in HDR before PostProcess.
        const char* anchor = HasRenderPass("FoamSprites") ? "FoamSprites"
                           : HasRenderPass("OceanSurface") ? "OceanSurface" : nullptr;
        if (!anchor) {
            return;
        }
        if (!AddPassAfter(anchor, m_underwaterBackdropCopyRenderPass).IsValid()) {
            DebugLog("Renderer::EnsureUnderwaterPassesInserted: backdrop copy insertion failed.\n");
            return;
        }
        if (!AddPassAfter("UnderwaterBackdropCopy", m_underwaterRenderPass).IsValid()) {
            DebugLog("Renderer::EnsureUnderwaterPassesInserted: underwater pass insertion failed.\n");
        }
    }

    void Renderer::EnsureFoamSpritePassInserted()
    {
        if (!m_foamSpriteRenderPass || !m_foamSpriteRenderPass->HasCapacity()) {
            return;
        }
        if (!HasRenderPass("FoamSprites")) {
            // Over the ocean (translucent, depth-tested against it); same Scene-phase slot reasoning as the ocean.
            const bool inserted =
                (HasRenderPass("OceanSurface") && AddPassAfter("OceanSurface", m_foamSpriteRenderPass).IsValid()) ||
                AddPassAfter("FluidSurface", m_foamSpriteRenderPass).IsValid();
            if (!inserted) {
                DebugLog("Renderer::EnsureFoamSpritePassInserted: no FluidSurface pass; the foam sprites are not drawn.\n");
                return;
            }
        }
        // The thickness pass always sits right before the sprites; it declares nothing while the composite is off.
        if (m_foamThicknessRenderPass && !HasRenderPass("FoamThickness") &&
            !AddPassBefore("FoamSprites", m_foamThicknessRenderPass).IsValid()) {
            DebugLog("Renderer::EnsureFoamSpritePassInserted: foam thickness pass insertion failed.\n");
        }
    }

    bool Renderer::AddPhaseCompletionNode(std::string_view phaseTag,
                                          std::string_view nodeName,
                                          const PhaseCompletionCallback& execute,
                                          PhaseCompletionMode mode,
                                          const RenderPassRequirements& requirements)
    {
        return m_passRegistry.AddPhaseCompletionNode(phaseTag, nodeName, execute, mode, requirements);
    }

    void Renderer::ClearPhaseCompletionNodes()
    {
        m_passRegistry.ClearPhaseCompletionNodes();
    }

    void Renderer::ClearPasses()
    {
        WaitForGPU();
        m_passRegistry.ClearPasses();
    }


    void Renderer::SetRenderPassSequence(const std::vector<RenderPassType>& sequence)
    {
        // Deferred lighting has a hard dependency on OpaqueGBuffer: Lighting samples the
        // GBuffer targets unconditionally, so a sequence without it renders from targets
        // nothing wrote. A caller-supplied sequence (the pass-builder UI) can legitimately
        // omit passes it does not expose, so restore this one rather than trusting the
        // list verbatim.
        std::vector<RenderPassType> effectiveSequence = sequence;
        const bool hasGBuffer = std::find(effectiveSequence.begin(), effectiveSequence.end(),
                                          RenderPassType::OpaqueGBuffer) != effectiveSequence.end();
        if (!hasGBuffer) {
            // Restore it at its default slot: before the passes that read it.
            const auto lightingIt = std::find(effectiveSequence.begin(), effectiveSequence.end(),
                                              RenderPassType::Lighting);
            const auto insertAt = (lightingIt != effectiveSequence.end()) ? lightingIt : effectiveSequence.begin();
            effectiveSequence.insert(insertAt, RenderPassType::OpaqueGBuffer);
            DebugLog("Renderer::SetRenderPassSequence: OpaqueGBuffer was missing from the "
                     "requested sequence and has been restored (deferred lighting requires it).\n");
        }

        m_passRegistry.SetRenderPassSequence(effectiveSequence);

        // Re-insert non-builtin nodes that were previously added via AddPassBefore/AddPassAfter.
        // SetRenderPassSequence calls ClearPasses() internally, which removes them.
        // Keep the probe grid after Lighting/Skybox so deferred PBR has already produced SceneColor.
        EnsureDebugProbeGridPassInserted();
        EnsureFluidSurfacePassInserted();
        EnsureParticlePassInserted();
        EnsureVolumetricCloudPassInserted();
        EnsureMeshShaderPassInserted();
        EnsureCrowdPassInserted();
        EnsureWireframeOverlayPassInserted();
        EnsureSsaoTemporalPassInserted();
        EnsureOceanSurfacePassInserted();
        EnsureFoamSpritePassInserted();
        EnsureUnderwaterPassesInserted();
    }

    void Renderer::EnsureDebugProbeGridPassInserted()
    {
        auto pass = m_debugVisualization.GetPass();
        if (!pass ||
            !pass->IsInitialized() ||
            HasRenderPass("DebugProbeGrid")) {
            return;
        }
        // After Lighting/Skybox so deferred PBR has already produced SceneColor.
        if (AddPassAfter("Skybox", pass).IsValid()) return;
        if (AddPassAfter("Lighting", pass).IsValid()) return;
        AddPass(pass);
    }

    void Renderer::ReinsertDebugProbeGrid()
    {
        EnsureDebugProbeGridPassInserted();
    }

    void Renderer::EnsureFluidSurfacePassInserted()
    {
        if (!m_fluidSurfaceRenderPass ||
            !m_fluidSurfaceRenderPass->IsInitialized() ||
            HasRenderPass("FluidSurface")) {
            return;
        }
        // After Lighting/Skybox so deferred PBR has already produced SceneColor. The ocean pass goes right after
        // it; this runs late (Fluid.Sim boot task), possibly after an app has already set its ocean mesh.
        if (AddPassAfter("Skybox", m_fluidSurfaceRenderPass).IsValid()) {
            EnsureFluidBackdropCopyInserted();
            EnsureOceanSurfacePassInserted();
            EnsureFoamSpritePassInserted();
        EnsureUnderwaterPassesInserted();
            return;
        }
        if (AddPassAfter("Lighting", m_fluidSurfaceRenderPass).IsValid()) {
            EnsureFluidBackdropCopyInserted();
            EnsureOceanSurfacePassInserted();
            EnsureFoamSpritePassInserted();
        EnsureUnderwaterPassesInserted();
            return;
        }
        AddPass(m_fluidSurfaceRenderPass);
        EnsureFluidBackdropCopyInserted();
        EnsureOceanSurfacePassInserted();
        EnsureFoamSpritePassInserted();
        EnsureUnderwaterPassesInserted();
    }

    void Renderer::EnsureSmokeVolumePassInserted()
    {
        if (!m_smokeVolumeRenderPass ||
            !m_smokeVolumeRenderPass->IsInitialized() ||
            HasRenderPass("SmokeVolume")) {
            return;
        }
        // After the water so smoke drawn above a pool composites over it, and after Skybox for the
        // same reason the water needs it: SceneColor has to already hold the scene the volume
        // blends against.
        if (AddPassAfter("FluidSurface", m_smokeVolumeRenderPass).IsValid()) return;
        if (AddPassAfter("Skybox", m_smokeVolumeRenderPass).IsValid()) return;
        if (AddPassAfter("Lighting", m_smokeVolumeRenderPass).IsValid()) return;
        AddPass(m_smokeVolumeRenderPass);
    }

    void Renderer::EnsureParticleVolumePassInserted()
    {
        if (!m_particleVolumeRenderPass ||
            !m_particleVolumeRenderPass->IsInitialized() ||
            HasRenderPass("ParticleVolume")) {
            return;
        }
        // Same slot as the smoke volume: after the opaque scene and sky, before tone mapping.
        if (AddPassAfter("SmokeVolume", m_particleVolumeRenderPass).IsValid()) return;
        if (AddPassAfter("FluidSurface", m_particleVolumeRenderPass).IsValid()) return;
        if (AddPassAfter("Skybox", m_particleVolumeRenderPass).IsValid()) return;
        if (AddPassAfter("Lighting", m_particleVolumeRenderPass).IsValid()) return;
        AddPass(m_particleVolumeRenderPass);
    }

    void Renderer::EnsureFluidBackdropCopyInserted()
    {
        if (HasRenderPass("FluidBackdropCopy")) {
            return;
        }
        if (!m_fluidBackdropCopyRenderPass) {
            m_fluidBackdropCopyRenderPass = std::make_shared<FluidBackdropCopyRenderPass>();
        }
        // Immediately before the water, so the snapshot is the scene the water will refract and
        // nothing drawn after it leaks into the backdrop.
        if (AddPassBefore("FluidSurface", m_fluidBackdropCopyRenderPass).IsValid()) {
            return;
        }
        DebugLog("Renderer::EnsureFluidBackdropCopyInserted: could not place the copy before FluidSurface; refraction stays off.\n");
    }

    void Renderer::ReinsertFluidSurface()
    {
        EnsureFluidSurfacePassInserted();
    }

    void Renderer::EnsureParticlePassInserted()
    {
        if (!m_particleRenderPass ||
            !m_particleRenderPass->IsInitialized() ||
            HasRenderPass("Particles")) {
            return;
        }
        if (AddPassAfter("FluidSurface", m_particleRenderPass).IsValid()) return;
        if (AddPassAfter("Skybox", m_particleRenderPass).IsValid()) return;
        if (AddPassAfter("Lighting", m_particleRenderPass).IsValid()) return;
        AddPass(m_particleRenderPass);
    }

    void Renderer::ReinsertParticles()
    {
        EnsureParticlePassInserted();
    }
}
