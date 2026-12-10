// RendererPassSequence.cpp
// Which passes exist and in what order: node and pass registration, the render-node presets, and
// the Ensure*PassInserted / Reinsert* calls that add an optional pass at the right point once its
// feature is switched on.
//
// Split from Renderer.cpp because it edits the pass list rather than executing it -- these run in
// response to a setting changing, never inside a frame.
#include "Renderer/Runtime/RendererPasses.h"
#include "Renderer/Passes/Debug/DebugProbeGridRenderPass.h"
import Sasami.Common;

#include <memory>
#include <vector>

namespace SasamiEngine::inline Renderer::Runtime
{
    RenderEngine::NodeHandle RenderEngine::AddNode(const std::shared_ptr<IRenderNode>& renderNode)
    {
        return m_passRegistry.AddNode(renderNode);
    }

    void RenderEngine::SetRenderNodePreset(std::shared_ptr<IRenderNode> renderNode)
    {
        m_passRegistry.SetRenderNodePreset(std::move(renderNode));
    }

    void RenderEngine::UseDefaultRenderNodePreset()
    {
        m_passRegistry.UseDefaultRenderNodePreset();
        EnsureTaggedPassesInserted();
    }

    void RenderEngine::UseToonRenderNodePreset()
    {
        m_passRegistry.UseToonRenderNodePreset();
        // The outline pass pushes vertices along smoothed normals (vertex stream 1); build them from now on.
        m_sceneSubmitter.SetBuildOutlineNormals(true);
        // Same follow-up insertions as the default preset (ToonEdge joins because this preset has ToonOutline).
        EnsureTaggedPassesInserted();
    }

    void RenderEngine::EnsureTaggedPassesInserted()
    {
        // Each call is a no-op when its pass is missing, uninitialized, disabled or already in the graph.
        // Passes placed "right after X" land in front of what was placed there earlier, so the order here
        // rebuilds the startup graph, where the fog is inserted first and the fluid / smoke / particle passes
        // arrive later from boot tasks: Skybox, FluidBackdropCopy, FluidSurface, Particles, SmokeVolume,
        // ParticleVolume, AerialPerspective, VolumetricFog. SWRT AO goes before the contact shadow passes.
        EnsureToonEdgePassInserted();
        EnsureSwrtAmbientOcclusionPassInserted();
        EnsureSwrtReSTIRLightingPassInserted();
        EnsureContactShadowPassesInserted();
        EnsureLightmapResolvePassInserted();
        EnsureVolumetricFogPassInserted();
        EnsureAerialPerspectivePassInserted();
        EnsureDebugProbeGridPassInserted();
        EnsureFluidSurfacePassInserted();
        EnsureSmokeVolumePassInserted();
        EnsureParticleVolumePassInserted();
        EnsureParticlePassInserted();
        EnsureFireworkSpritePassInserted();
        EnsureGaussianSplatPassInserted();
        EnsureVolumetricCloudPassInserted();
        EnsureMeshShaderPassInserted();
        EnsureCrowdPassInserted();
        EnsureWireframeOverlayPassInserted();
        EnsureDeferredDecalPassInserted();
        EnsureSsaoTemporalPassInserted();
        EnsureVirtualShadowPassInserted();
        EnsureOceanSurfacePassInserted();
        EnsureFoamSpritePassInserted();
        EnsureUnderwaterPassesInserted();
        // Last, so the blur lands straight after Lighting, in front of the passes placed there above.
        EnsureSubsurfacePassesInserted();
    }

    RenderEngine::PassHandle RenderEngine::AddPass(const std::shared_ptr<IRenderPass>& renderPass)
    {
        return m_passRegistry.AddPass(renderPass);
    }

    RenderEngine::PassHandle RenderEngine::AddPassBefore(std::string_view targetTag, const std::shared_ptr<IRenderPass>& renderPass)
    {
        return m_passRegistry.AddPassBefore(targetTag, renderPass);
    }

    RenderEngine::PassHandle RenderEngine::AddPassAfter(std::string_view targetTag, const std::shared_ptr<IRenderPass>& renderPass)
    {
        return m_passRegistry.AddPassAfter(targetTag, renderPass);
    }

    bool RenderEngine::ReplacePass(std::string_view targetTag, const std::shared_ptr<IRenderPass>& renderPass)
    {
        return m_passRegistry.ReplacePass(targetTag, renderPass);
    }

    bool RenderEngine::HasRenderPass(std::string_view tag) const
    {
        const auto& passes = m_passRegistry.GetPasses();
        return std::any_of(passes.begin(), passes.end(),
                           [tag](const std::shared_ptr<IRenderPass>& pass) {
                               return pass && pass->Tag() == tag;
                           });
    }

    std::vector<std::string> RenderEngine::GetRenderPassTags() const
    {
        std::vector<std::string> tags;
        for (const std::shared_ptr<IRenderPass>& pass : m_passRegistry.GetPasses()) {
            if (pass) {
                tags.emplace_back(pass->Tag());
            }
        }
        return tags;
    }

    void RenderEngine::EnsureVolumetricCloudPassInserted()
    {
        if (!m_passes.volumetricCloudRenderPass ||
            !m_settings.volumetricCloudEnabled ||
            HasRenderPass("VolumetricCloud")) {
            return;
        }

        m_passes.volumetricCloudRenderPass->SetEnabled(true);
        if (AddPassAfter("Skybox", m_passes.volumetricCloudRenderPass).IsValid()) return;
        if (AddPassAfter("ProceduralSky", m_passes.volumetricCloudRenderPass).IsValid()) return;
        if (AddPassAfter("Lighting", m_passes.volumetricCloudRenderPass).IsValid()) return;
        AddPass(m_passes.volumetricCloudRenderPass);
    }

    void RenderEngine::EnsureMeshShaderPassInserted()
    {
        if (!m_passes.meshShaderRenderPass ||
            !m_pipelineStateCache.GetMeshShaderPipelineState().Get() ||
            !m_pipelineStateCache.GetMeshShaderRootSignature().Get() ||
            HasRenderPass("MeshShader")) {
            return;
        }

        AddPassAfter("OpaqueGBuffer", m_passes.meshShaderRenderPass);
    }

    void RenderEngine::EnsureCrowdPassInserted()
    {
        if (!m_passes.crowdRenderPass ||
            !m_passes.crowdRenderPass->IsInitialized() ||
            HasRenderPass("Crowd")) {
            return;
        }

        if (HasRenderPass("MeshShader") && AddPassAfter("MeshShader", m_passes.crowdRenderPass).IsValid()) return;
        AddPassAfter("OpaqueGBuffer", m_passes.crowdRenderPass);
    }

    void RenderEngine::EnsureToonEdgePassInserted()
    {
        // Right after the inverted hull, or after Lighting in presets without one (StylizedPbr lines in
        // PBRApp); the pass declares nothing unless toon.outline mode= or stylized outline=1 asks for it.
        if (!m_passes.toonEdgeRenderPass || HasRenderPass("ToonEdge")) {
            return;
        }
        const char* anchor = HasRenderPass("ToonOutline") ? "ToonOutline" : "Lighting";
        if (!HasRenderPass(anchor)) {
            return;
        }
        if (!AddPassAfter(anchor, m_passes.toonEdgeRenderPass).IsValid()) {
            DebugLog("Renderer::EnsureToonEdgePassInserted: insertion after the outline / lighting pass failed.\n");
        }
    }

    void RenderEngine::EnsureVolumetricFogPassInserted()
    {
        // Always inserted (it declares nothing while disabled). After the sky so sky pixels get the
        // haze too; the cloud pass inserts itself right after "Skybox", i.e. before the fog.
        if (!m_passes.volumetricFogRenderPass || HasRenderPass("VolumetricFog")) {
            return;
        }
        if (AddPassAfter("Skybox", m_passes.volumetricFogRenderPass).IsValid()) return;
        if (AddPassAfter("ProceduralSky", m_passes.volumetricFogRenderPass).IsValid()) return;
        if (!AddPassAfter("Lighting", m_passes.volumetricFogRenderPass).IsValid()) {
            DebugLog("Renderer::EnsureVolumetricFogPassInserted: no Skybox/ProceduralSky/Lighting pass.\n");
        }
    }

    void RenderEngine::EnsureAerialPerspectivePassInserted()
    {
        // Always inserted (it declares nothing while the atmosphere is off), right before the height fog so
        // the fog's local haze lies over the distant atmospheric one. Waits for VolumetricFog to be in place.
        if (!m_passes.aerialPerspectiveRenderPass || HasRenderPass("AerialPerspective") || !HasRenderPass("VolumetricFog")) {
            return;
        }
        if (!AddPassBefore("VolumetricFog", m_passes.aerialPerspectiveRenderPass).IsValid()) {
            DebugLog("Renderer::EnsureAerialPerspectivePassInserted: insertion before VolumetricFog failed.\n");
        }
    }

    void RenderEngine::EnsureContactShadowPassesInserted()
    {
        // Always inserted (each pass declares nothing while inactive), so `render.contactshadow blur`
        // needs no reinsertion. Mask, BlurH, BlurV run in that order right before Lighting.
        if (!HasRenderPass("Lighting")) {
            return;
        }
        for (const auto& pass : m_passes.contactShadowRenderPasses) {
            if (!pass || HasRenderPass(pass->Tag())) {
                continue;
            }
            if (!AddPassBefore("Lighting", pass).IsValid()) {
                DebugLog("Renderer::EnsureContactShadowPassesInserted: insertion before Lighting failed.\n");
            }
        }
    }

    void RenderEngine::EnsureSubsurfacePassesInserted()
    {
        // Always inserted (each pass declares nothing while inactive), so `render.sss` needs no reinsertion.
        // BlurH then BlurV right after Lighting: the vertical pass adds the diffuse back before fog, sky
        // effects or particles touch SceneColor. A pass inserted "after Lighting" later (a boot task in a
        // scene without a sky) lands in front of them; see Docs/Notes/subsurface-scattering.md.
        if (!HasRenderPass("Lighting")) {
            return;
        }
        const auto& blurH = m_passes.subsurfaceRenderPasses[0];
        const auto& blurV = m_passes.subsurfaceRenderPasses[1];
        if (blurH && !HasRenderPass(blurH->Tag()) && !AddPassAfter("Lighting", blurH).IsValid()) {
            DebugLog("Renderer::EnsureSubsurfacePassesInserted: insertion after Lighting failed.\n");
        }
        if (blurV && !HasRenderPass(blurV->Tag()) && !AddPassAfter(blurH->Tag(), blurV).IsValid()) {
            DebugLog("Renderer::EnsureSubsurfacePassesInserted: insertion after SubsurfaceBlurH failed.\n");
        }
    }

    void RenderEngine::EnsureLightmapResolvePassInserted()
    {
        // Always inserted (it declares nothing while inactive), right before Lighting so every GBuffer
        // writer (decals, crowd, mesh shader) has run.
        if (!m_passes.lightmapResolveRenderPass || HasRenderPass("LightmapResolve") || !HasRenderPass("Lighting")) {
            return;
        }
        if (!AddPassBefore("Lighting", m_passes.lightmapResolveRenderPass).IsValid()) {
            DebugLog("Renderer::EnsureLightmapResolvePassInserted: insertion before Lighting failed.\n");
        }
    }

    void RenderEngine::EnsureSwrtAmbientOcclusionPassInserted()
    {
        // Always inserted; it does nothing while the renderer leaves its service empty. Before the
        // contact shadow passes so it sits right after the GBuffer/SSAO work.
        if (!m_passes.swrtAmbientOcclusionRenderPass || HasRenderPass("SwrtAmbientOcclusion") || !HasRenderPass("Lighting")) {
            return;
        }
        if (!AddPassBefore("Lighting", m_passes.swrtAmbientOcclusionRenderPass).IsValid()) {
            DebugLog("Renderer::EnsureSwrtAmbientOcclusionPassInserted: insertion before Lighting failed.\n");
        }
    }

    void RenderEngine::EnsureSwrtReSTIRLightingPassInserted()
    {
        // Always inserted like SWRT AO; it does nothing while the renderer leaves its service empty.
        if (!m_passes.swrtReSTIRLightingRenderPass || HasRenderPass("SwrtReSTIRLighting") || !HasRenderPass("Lighting")) {
            return;
        }
        if (!AddPassBefore("Lighting", m_passes.swrtReSTIRLightingRenderPass).IsValid()) {
            DebugLog("Renderer::EnsureSwrtReSTIRLightingPassInserted: insertion before Lighting failed.\n");
        }
    }

    void RenderEngine::EnsureSsaoTemporalPassInserted()
    {
        // Inserted only once temporal accumulation is turned on; it declares the SSAOTemporal targets.
        if (!m_passes.ssaoTemporalRenderPass || !m_ssaoStability.temporal || HasRenderPass("SSAOTemporal") ||
            !HasRenderPass("SSAOBlur")) {
            return;
        }
        if (!AddPassAfter("SSAOBlur", m_passes.ssaoTemporalRenderPass).IsValid()) {
            DebugLog("Renderer::EnsureSsaoTemporalPassInserted: insertion after SSAOBlur failed.\n");
        }
    }

    void RenderEngine::EnsureVirtualShadowPassInserted()
    {
        // Inserted on the first `render.vsm frame 1` and kept (disabled it declares nothing). Before
        // Lighting so every pass that writes SceneDepth (OpaqueGBuffer, MeshShader, Crowd) ran first.
        if (!m_passes.virtualShadowRenderPass || !m_passes.virtualShadowRenderPass->IsEnabled() ||
            HasRenderPass("VirtualShadow")) {
            return;
        }
        if (!AddPassBefore("Lighting", m_passes.virtualShadowRenderPass).IsValid()) {
            DebugLog("Renderer::EnsureVirtualShadowPassInserted: insertion before Lighting failed.\n");
        }
    }

    void RenderEngine::EnsureWireframeOverlayPassInserted()
    {
        // Inserted only while enabled, so a renderer that never turns it on keeps its graph as is.
        if (!m_passes.wireframeOverlayRenderPass ||
            !m_passes.wireframeOverlayRenderPass->IsEnabled() ||
            HasRenderPass("WireframeOverlay")) {
            return;
        }

        // Before tone mapping, so the edges land in HDR SceneColor next to the lit image.
        if (HasRenderPass("PostProcess") && AddPassBefore("PostProcess", m_passes.wireframeOverlayRenderPass).IsValid()) return;
        AddPass(m_passes.wireframeOverlayRenderPass);
    }

    void RenderEngine::EnsureDeferredDecalPassInserted()
    {
        // Inserted only while enabled. After the last GBuffer writer present now; MeshShader / Crowd inserted
        // later go right after OpaqueGBuffer / MeshShader and so still land in front of the decals.
        if (!m_passes.deferredDecalRenderPass ||
            !m_passes.deferredDecalRenderPass->IsEnabled() ||
            HasRenderPass("DeferredDecal") ||
            !HasRenderPass("OpaqueGBuffer")) {
            return;
        }
        for (const char* tag : { "Crowd", "MeshShader", "OpaqueGBuffer" }) {
            if (HasRenderPass(tag) && AddPassAfter(tag, m_passes.deferredDecalRenderPass).IsValid()) return;
        }
        DebugLog("Renderer::EnsureDeferredDecalPassInserted: insertion after the GBuffer passes failed.\n");
    }

    bool RenderEngine::EnsureOceanSurfacePass()
    {
        if (m_passes.oceanSurfaceRenderPass) {
            return m_passes.oceanSurfaceRenderPass->IsInitialized();
        }
        if (!m_device) {
            return false;
        }
        m_passes.oceanSurfaceRenderPass = std::make_shared<OceanSurfaceRenderPass>();
        if (!m_passes.oceanSurfaceRenderPass->Initialize(*m_device)) {
            DebugLog("Renderer::EnsureOceanSurfacePass: OceanSurfaceRenderPass initialization failed.\n");
            return false;
        }
        return true;
    }

    void RenderEngine::EnsureOceanSurfacePassInserted()
    {
        // Inserted only once a mesh is set, so other apps keep their graph as is.
        if (!m_passes.oceanSurfaceRenderPass ||
            !m_passes.oceanSurfaceRenderPass->HasMesh() ||
            HasRenderPass("OceanSurface")) {
            return;
        }
        // Right after the heightfield water: FluidBackdropCopy snapshots SceneColor before "FluidSurface",
        // and the ocean refracts that snapshot. Never after PostProcess (DependsOnPrevious in the Scene phase
        // would make a cycle with the phase order).
        if (AddPassAfter("FluidSurface", m_passes.oceanSurfaceRenderPass).IsValid()) {
            EnsureFoamSpritePassInserted();
            EnsureUnderwaterPassesInserted();
            return;
        }
        DebugLog("Renderer::EnsureOceanSurfacePassInserted: no FluidSurface pass; the ocean is not drawn.\n");
    }

    bool RenderEngine::EnsureUnderwaterPasses()
    {
        if (m_passes.underwaterRenderPass) {
            return m_passes.underwaterRenderPass->IsInitialized();
        }
        if (!m_device) {
            return false;
        }
        m_passes.underwaterRenderPass = std::make_shared<UnderwaterRenderPass>();
        m_passes.underwaterBackdropCopyRenderPass = std::make_shared<UnderwaterBackdropCopyRenderPass>();
        if (!m_passes.underwaterRenderPass->Initialize(*m_device)) {
            DebugLog("Renderer::EnsureUnderwaterPasses: UnderwaterRenderPass initialization failed.\n");
            return false;
        }
        return true;
    }

    void RenderEngine::EnsureUnderwaterPassesInserted()
    {
        if (!m_passes.underwaterRenderPass || !m_passes.underwaterRenderPass->IsInitialized() || HasRenderPass("Underwater")) {
            return;
        }
        // Over everything the ocean pass family drew (sea, then foam sprites), still in HDR before PostProcess.
        const char* anchor = HasRenderPass("FoamSprites") ? "FoamSprites"
                           : HasRenderPass("OceanSurface") ? "OceanSurface" : nullptr;
        if (!anchor) {
            return;
        }
        if (!AddPassAfter(anchor, m_passes.underwaterBackdropCopyRenderPass).IsValid()) {
            DebugLog("Renderer::EnsureUnderwaterPassesInserted: backdrop copy insertion failed.\n");
            return;
        }
        if (!AddPassAfter("UnderwaterBackdropCopy", m_passes.underwaterRenderPass).IsValid()) {
            DebugLog("Renderer::EnsureUnderwaterPassesInserted: underwater pass insertion failed.\n");
        }
    }

    void RenderEngine::EnsureFoamSpritePassInserted()
    {
        if (!m_passes.foamSpriteRenderPass || !m_passes.foamSpriteRenderPass->HasCapacity()) {
            return;
        }
        if (!HasRenderPass("FoamSprites")) {
            // Over the ocean (translucent, depth-tested against it); same Scene-phase slot reasoning as the ocean.
            const bool inserted =
                (HasRenderPass("OceanSurface") && AddPassAfter("OceanSurface", m_passes.foamSpriteRenderPass).IsValid()) ||
                AddPassAfter("FluidSurface", m_passes.foamSpriteRenderPass).IsValid();
            if (!inserted) {
                DebugLog("Renderer::EnsureFoamSpritePassInserted: no FluidSurface pass; the foam sprites are not drawn.\n");
                return;
            }
        }
        // The thickness pass always sits right before the sprites; it declares nothing while the composite is off.
        if (m_passes.foamThicknessRenderPass && !HasRenderPass("FoamThickness") &&
            !AddPassBefore("FoamSprites", m_passes.foamThicknessRenderPass).IsValid()) {
            DebugLog("Renderer::EnsureFoamSpritePassInserted: foam thickness pass insertion failed.\n");
        }
    }

    bool RenderEngine::AddPhaseCompletionNode(std::string_view phaseTag,
                                          std::string_view nodeName,
                                          const PhaseCompletionCallback& execute,
                                          PhaseCompletionMode mode,
                                          const RenderPassRequirements& requirements)
    {
        return m_passRegistry.AddPhaseCompletionNode(phaseTag, nodeName, execute, mode, requirements);
    }

    void RenderEngine::ClearPhaseCompletionNodes()
    {
        m_passRegistry.ClearPhaseCompletionNodes();
    }

    void RenderEngine::ClearPasses()
    {
        WaitForGPU();
        m_passRegistry.ClearPasses();
    }


    void RenderEngine::SetRenderPassSequence(const std::vector<RenderPassType>& sequence)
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
        // SetRenderPassSequence calls ClearPasses() internally, which removes them. This list used to
        // miss the fog, aerial perspective, contact shadow, SWRT AO, smoke volume and particle volume passes,
        // so a pass-builder edit dropped them.
        EnsureTaggedPassesInserted();
    }

    void RenderEngine::EnsureDebugProbeGridPassInserted()
    {
        auto pass = m_debugVisualization.GetPass();
        if (!pass ||
            !pass->IsInitialized() ||
            HasRenderPass("DebugProbeGrid")) {
            return;
        }
        // Right before the sky: after Lighting and the reflection composites (so deferred PBR has
        // produced SceneColor and SSR/SWRT never see the spheres), and before every forward pass that
        // other Ensure* calls insert after "Skybox" (fluid, particles, smoke/particle volumes, clouds,
        // fog) and the transparent passes. The spheres write depth, so those passes are depth-tested
        // against them and the sky (GreaterEqual against the far plane) does not paint over them.
        // Inserted after "Skybox" it ended up behind those passes and covered translucent objects.
        if (AddPassBefore("Skybox", pass).IsValid()) return;
        if (AddPassBefore("ProceduralSky", pass).IsValid()) return;
        if (AddPassAfter("Lighting", pass).IsValid()) return;
        AddPass(pass);
    }

    void RenderEngine::ReinsertDebugProbeGrid()
    {
        EnsureDebugProbeGridPassInserted();
    }

    void RenderEngine::EnsureFluidSurfacePassInserted()
    {
        if (!m_passes.fluidSurfaceRenderPass ||
            !m_passes.fluidSurfaceRenderPass->IsInitialized() ||
            HasRenderPass("FluidSurface")) {
            return;
        }
        // After Lighting/Skybox so deferred PBR has already produced SceneColor. The ocean pass goes right after
        // it; this runs late (Fluid.Sim boot task), possibly after an app has already set its ocean mesh.
        if (!AddPassAfter("Skybox", m_passes.fluidSurfaceRenderPass).IsValid() &&
            !AddPassAfter("Lighting", m_passes.fluidSurfaceRenderPass).IsValid()) {
            AddPass(m_passes.fluidSurfaceRenderPass);
        }
        EnsureFluidBackdropCopyInserted();
        EnsureOceanSurfacePassInserted();
        EnsureFoamSpritePassInserted();
        EnsureUnderwaterPassesInserted();
        // A render-node preset switch rebuilds the list and comes back through here: put the debug
        // particles back while they are switched on (SetFluidDebugParticlesEnabled inserts them otherwise).
        if (m_passes.fluidDebugParticlesRenderPass && m_passes.fluidDebugParticlesRenderPass->IsEnabled()) {
            EnsureFluidDebugParticlesPassInserted();
        }
    }

    void RenderEngine::EnsureFluidDebugParticlesPassInserted()
    {
        if (!m_passes.fluidDebugParticlesRenderPass ||
            !m_passes.fluidDebugParticlesRenderPass->IsInitialized() ||
            HasRenderPass("FluidDebugParticles")) {
            return;
        }
        // Opaque spheres with depth write: right after the water surface, so the half above the
        // surface shows and the surface does not refract them. Until FluidSurface is in the list
        // (it arrives late from the Fluid.Sim boot task) nothing is inserted; EnsureFluidSurfacePassInserted
        // calls this again once it has inserted the surface.
        AddPassAfter("FluidSurface", m_passes.fluidDebugParticlesRenderPass);
    }

    void RenderEngine::EnsureSmokeVolumePassInserted()
    {
        if (!m_passes.smokeVolumeRenderPass ||
            !m_passes.smokeVolumeRenderPass->IsInitialized() ||
            HasRenderPass("SmokeVolume")) {
            return;
        }
        // After the water so smoke drawn above a pool composites over it, and after Skybox for the
        // same reason the water needs it: SceneColor has to already hold the scene the volume
        // blends against.
        if (AddPassAfter("FluidSurface", m_passes.smokeVolumeRenderPass).IsValid()) return;
        if (AddPassAfter("Skybox", m_passes.smokeVolumeRenderPass).IsValid()) return;
        if (AddPassAfter("Lighting", m_passes.smokeVolumeRenderPass).IsValid()) return;
        AddPass(m_passes.smokeVolumeRenderPass);
    }

    void RenderEngine::EnsureParticleVolumePassInserted()
    {
        if (!m_passes.particleVolumeRenderPass ||
            !m_passes.particleVolumeRenderPass->IsInitialized() ||
            HasRenderPass("ParticleVolume")) {
            return;
        }
        // Same slot as the smoke volume: after the opaque scene and sky, before tone mapping.
        if (AddPassAfter("SmokeVolume", m_passes.particleVolumeRenderPass).IsValid()) return;
        if (AddPassAfter("FluidSurface", m_passes.particleVolumeRenderPass).IsValid()) return;
        if (AddPassAfter("Skybox", m_passes.particleVolumeRenderPass).IsValid()) return;
        if (AddPassAfter("Lighting", m_passes.particleVolumeRenderPass).IsValid()) return;
        AddPass(m_passes.particleVolumeRenderPass);
    }

    void RenderEngine::EnsureFluidBackdropCopyInserted()
    {
        if (HasRenderPass("FluidBackdropCopy")) {
            return;
        }
        if (!m_passes.fluidBackdropCopyRenderPass) {
            m_passes.fluidBackdropCopyRenderPass = std::make_shared<FluidBackdropCopyRenderPass>();
        }
        // Immediately before the water, so the snapshot is the scene the water will refract and
        // nothing drawn after it leaks into the backdrop.
        if (AddPassBefore("FluidSurface", m_passes.fluidBackdropCopyRenderPass).IsValid()) {
            return;
        }
        DebugLog("Renderer::EnsureFluidBackdropCopyInserted: could not place the copy before FluidSurface; refraction stays off.\n");
    }

    void RenderEngine::ReinsertFluidSurface()
    {
        EnsureFluidSurfacePassInserted();
    }

    void RenderEngine::EnsureParticlePassInserted()
    {
        if (!m_passes.particleRenderPass ||
            !m_passes.particleRenderPass->IsInitialized() ||
            HasRenderPass("Particles")) {
            return;
        }
        if (AddPassAfter("FluidSurface", m_passes.particleRenderPass).IsValid()) return;
        if (AddPassAfter("Skybox", m_passes.particleRenderPass).IsValid()) return;
        if (AddPassAfter("Lighting", m_passes.particleRenderPass).IsValid()) return;
        AddPass(m_passes.particleRenderPass);
    }

    void RenderEngine::EnsureFireworkSpritePassInserted()
    {
        if (!m_passes.fireworkSpriteRenderPass ||
            !m_passes.fireworkSpriteRenderPass->HasCapacity() ||
            HasRenderPass("FireworkSprites")) {
            return;
        }
        // Emissive and additive, so the order among the other Scene-phase translucent passes does not matter;
        // next to the GPU particles, else after the sky, before PostProcess either way.
        if (AddPassAfter("Particles", m_passes.fireworkSpriteRenderPass).IsValid()) return;
        if (AddPassAfter("Skybox", m_passes.fireworkSpriteRenderPass).IsValid()) return;
        if (AddPassAfter("Lighting", m_passes.fireworkSpriteRenderPass).IsValid()) return;
        DebugLog("Renderer::EnsureFireworkSpritePassInserted: no Particles / Skybox / Lighting pass; the fireworks are not drawn.\n");
    }

    void RenderEngine::EnsureGaussianSplatPassInserted()
    {
        if (!m_passes.gaussianSplatRenderPass ||
            !m_passes.gaussianSplatRenderPass->HasSplats() ||
            HasRenderPass("GaussianSplats")) {
            return;
        }
        // Translucent over the opaque scene and the sky, before PostProcess; same slot as the firework sprites.
        if (AddPassAfter("Particles", m_passes.gaussianSplatRenderPass).IsValid()) return;
        if (AddPassAfter("Skybox", m_passes.gaussianSplatRenderPass).IsValid()) return;
        if (AddPassAfter("Lighting", m_passes.gaussianSplatRenderPass).IsValid()) return;
        DebugLog("Renderer::EnsureGaussianSplatPassInserted: no Particles / Skybox / Lighting pass; the splats are not drawn.\n");
    }

    void RenderEngine::ReinsertParticles()
    {
        EnsureParticlePassInserted();
    }
}
