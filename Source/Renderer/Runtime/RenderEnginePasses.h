#pragma once
#include <memory>

// Render passes are held through shared_ptr only; their headers are included by the .cpp files that use them.
namespace SasamiEngine::inline Renderer
{
    class AerialPerspectiveRenderPass;
    class ContactShadowRenderPass;
    class CrowdRenderPass;
    class DeferredDecalRenderPass;
    class DeferredLightingRenderPass;
    class FluidBackdropCopyRenderPass;
    class FluidDebugParticlesRenderPass;
    class FluidSurfaceRenderPass;
    class FireworkSpriteRenderPass;
    class FoamSpriteRenderPass;
    class GaussianSplatRenderPass;
    class FoamThicknessRenderPass;
    class GBufferRenderPass;
    class LightmapResolveRenderPass;
    class MeshShaderRenderPass;
    class OceanSurfaceRenderPass;
    class ParticleRenderPass;
    class ParticleVolumeRenderPass;
    class PostProcessRenderPass;
    class ProceduralSkyRenderPass;
    class RayTracingRenderPass;
    class ScreenSpaceReflectionCompositeRenderPass;
    class ScreenSpaceReflectionRenderPass;
    class ShadowRenderPass;
    class SkyboxRenderPass;
    class SmokeVolumeRenderPass;
    class SoftwareReflectionCompositeRenderPass;
    class SoftwareReflectionRenderPass;
    class SSAOBlurRenderPass;
    class SSAORenderPass;
    class SSAOTemporalRenderPass;
    class SubsurfaceScatteringRenderPass;
    class MotionVectorRenderPass;
    class TemporalUpscaler;
    class SwrtAmbientOcclusionRenderPass;
    class SwrtReSTIRLightingRenderPass;
    class ToonEdgeRenderPass;
    class TransparentBackfaceDistanceRenderPass;
    class TransparentCompositeRenderPass;
    class TransparentLightingRenderPass;
    class TransparentSceneColorCopyRenderPass;
    class UnderwaterBackdropCopyRenderPass;
    class UnderwaterRenderPass;
    class VolumetricCloudRenderPass;
    class VolumetricFogRenderPass;
    class WireframeOverlayRenderPass;
}

namespace SasamiEngine::inline Renderer::VirtualShadow
{
    class VirtualShadowRenderPass;
}

namespace SasamiEngine::inline Renderer::Runtime
{
    // The render pass instances RenderEngine creates and drives (RenderEngine::m_passes). Created in the
    // RenderEngine constructor / RendererInitialization.cpp or on first use; the sequence and the render graph
    // hold further references through RenderPassRegistry. Kept apart from Renderer.h so adding a pass does not
    // add a forward declaration and a member there.
    struct RenderEnginePasses
    {
        std::shared_ptr<ShadowRenderPass> shadowRenderPass;
        std::shared_ptr<GBufferRenderPass> opaqueGBufferRenderPass;
        std::shared_ptr<DeferredLightingRenderPass> lightingRenderPass;
        std::shared_ptr<TransparentLightingRenderPass> transparentLightingRenderPass;
        std::shared_ptr<TransparentBackfaceDistanceRenderPass> transparentBackfaceDistanceRenderPass;
        std::shared_ptr<TransparentCompositeRenderPass> transparentCompositeRenderPass;
        std::shared_ptr<TransparentSceneColorCopyRenderPass> transparentSceneColorCopyRenderPass;
        std::shared_ptr<SkyboxRenderPass> skyboxRenderPass;
        std::shared_ptr<PostProcessRenderPass> postProcessRenderPass;
        std::shared_ptr<RayTracingRenderPass> rayTracingRenderPass;
        std::shared_ptr<SSAORenderPass> ssaoRenderPass;
        std::shared_ptr<SSAOBlurRenderPass> ssaoBlurRenderPass;
        std::shared_ptr<SSAOTemporalRenderPass> ssaoTemporalRenderPass;
        // Mask, horizontal blur, vertical blur (ContactShadowRenderPass::Stage order).
        std::shared_ptr<ContactShadowRenderPass> contactShadowRenderPasses[3];
        // Screen-space subsurface scattering: horizontal blur, vertical blur + add (Stage order).
        std::shared_ptr<SubsurfaceScatteringRenderPass> subsurfaceRenderPasses[2];
        // Lightmap L2 screen resolve (`lightmap mode vis|irr`); always inserted, inactive while the mode is off.
        std::shared_ptr<LightmapResolveRenderPass> lightmapResolveRenderPass;
        std::shared_ptr<SwrtAmbientOcclusionRenderPass> swrtAmbientOcclusionRenderPass;
        std::shared_ptr<SwrtReSTIRLightingRenderPass> swrtReSTIRLightingRenderPass;
        std::shared_ptr<ToonEdgeRenderPass> toonEdgeRenderPass;
        std::shared_ptr<VolumetricFogRenderPass> volumetricFogRenderPass;
        std::shared_ptr<AerialPerspectiveRenderPass> aerialPerspectiveRenderPass;
        std::shared_ptr<ScreenSpaceReflectionRenderPass> screenSpaceReflectionRenderPass;
        std::shared_ptr<ScreenSpaceReflectionCompositeRenderPass> screenSpaceReflectionCompositeRenderPass;
        std::shared_ptr<SoftwareReflectionRenderPass> softwareReflectionRenderPass;
        std::shared_ptr<SoftwareReflectionCompositeRenderPass> softwareReflectionCompositeRenderPass;
        std::shared_ptr<ProceduralSkyRenderPass> proceduralSkyRenderPass;
        std::shared_ptr<VolumetricCloudRenderPass> volumetricCloudRenderPass;
        std::shared_ptr<MeshShaderRenderPass> meshShaderRenderPass;
        std::shared_ptr<FluidSurfaceRenderPass> fluidSurfaceRenderPass;
        std::shared_ptr<FluidDebugParticlesRenderPass> fluidDebugParticlesRenderPass;
        // Snapshots SceneColor for the water to refract; inserted alongside the fluid pass.
        std::shared_ptr<FluidBackdropCopyRenderPass> fluidBackdropCopyRenderPass;
        std::shared_ptr<SmokeVolumeRenderPass> smokeVolumeRenderPass;
        std::shared_ptr<ParticleVolumeRenderPass> particleVolumeRenderPass;
        std::shared_ptr<ParticleRenderPass> particleRenderPass;
        std::shared_ptr<FireworkSpriteRenderPass> fireworkSpriteRenderPass;
        std::shared_ptr<GaussianSplatRenderPass> gaussianSplatRenderPass;
        std::shared_ptr<CrowdRenderPass> crowdRenderPass;
        std::shared_ptr<WireframeOverlayRenderPass> wireframeOverlayRenderPass;
        std::shared_ptr<DeferredDecalRenderPass> deferredDecalRenderPass;
        std::shared_ptr<OceanSurfaceRenderPass> oceanSurfaceRenderPass;
        std::shared_ptr<FoamSpriteRenderPass> foamSpriteRenderPass;
        std::shared_ptr<FoamThicknessRenderPass> foamThicknessRenderPass;
        std::shared_ptr<UnderwaterBackdropCopyRenderPass> underwaterBackdropCopyRenderPass;
        std::shared_ptr<UnderwaterRenderPass> underwaterRenderPass;
        // Temporal upscaling camera motion vectors; created on first use (RendererTemporalUpscale.cpp).
        std::shared_ptr<MotionVectorRenderPass> motionVectorRenderPass;
        // VSM-V3b frame path (`render.vsm frame 1`); also owns the device-lifetime one-shot check classes.
        std::shared_ptr<VirtualShadow::VirtualShadowRenderPass> virtualShadowRenderPass;
    };
}
