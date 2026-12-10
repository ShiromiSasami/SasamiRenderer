#pragma once

namespace SasamiEngine::inline Renderer::Settings
{
    namespace RendererEnums
    {
        enum class GBufferDebugView
        {
            FinalLit = 0,
            Albedo = 1,
            Normal = 2,
            Roughness = 3,
            Metallic = 4,
            AmbientOcclusion = 5,
            Shadow = 6,
            Emissive = 7,
            RuntimeAmbientOcclusionRaw = 8,
            RuntimeAmbientOcclusionFiltered = 9,
            DirectionalLightDirection = 10,
            DirectionalLightNdotL = 11,
            ReflectionRadiance = 12,
            ReflectionAlpha = 13,
            SwrtReflectionHitDistance = 14,
            SwrtReflectionComposite = 15,
            // Flat colour per selected CSM cascade (red/green/blue/yellow for 0..3,
            // magenta past the last cascade). Diagnostic for close-range shadow instability.
            ShadowCascadeIndex = 16,
            // GI-V1: one term of the deferred lighting sum (DeferredLighting_PS, not the GBuffer debug PS).
            // Indirect diffuse = GI probes / sky ambient / IBL irradiance; indirect specular = probe /
            // sky IBL specular after the SSR/SWRT coverage fade, plus the SSR/SWRT composite (which
            // runs for this view as for FinalLit); direct = sun + point + spot lights. Linear HDR, tone mapped like the final image.
            IndirectDiffuse = 17,
            IndirectSpecular = 18,
            DirectLighting = 19,
            // Incoming indirect light E/pi at the pixel before albedo / AO / Fresnel (what the GI probes,
            // IBL or sky ambient deliver), so a colour carried by the bounce shows on any surface.
            IndirectIrradiance = 20,
            // Indirect diffuse + indirect specular (both BRDF terms of the secondary light, with the
            // SSR/SWRT composite like IndirectSpecular).
            IndirectTotal = 21,
            // GBuffer SpecularWorkflow target (GBufferDebug_PS): raw rgb (F0 for spec-gloss, face-shadow
            // lit factor in .r for toon faces), and the .a shading selector as a flat colour per model
            // (grey metal-rough, cyan spec-gloss, orange toon, pink toon face, green toon hair).
            SpecularWorkflow = 22,
            ShadingModel = 23,
            Count,

            // Backward compatibility aliases.
            ScreenSpaceAmbientOcclusionRaw = RuntimeAmbientOcclusionRaw,
            ScreenSpaceAmbientOcclusionFiltered = RuntimeAmbientOcclusionFiltered,
        };

        enum class RenderPathMode
        {
            Raster = 0,
            HardwareRayTracing = 1,
        };

        // The one technique that supplies indirect lighting (task 20260903-todo113, user decision
        // 2026-11-08: a literal four-way choice, GI by default). The probe grid gives indirect
        // DIFFUSE only and SSR / SWRT give indirect SPECULAR only, so picking a reflection method
        // turns the probes off and the diffuse falls back to IBL / sky ambient (DeferredLighting_PS);
        // picking GI turns every reflection off. HardwareRayTracing is the whole-pipeline DXR path
        // (render.path 1), which reads neither the probes nor the raster reflections.
        // None is not offered in the UI; it is what the state reads when GI was switched off by
        // hand (render.gi off) and no reflection is on.
        enum class IndirectLightingMethod
        {
            None = 0,
            ProbeGI = 1,
            ScreenSpaceReflection = 2,
            SoftwareRayTracedReflection = 3,
            HardwareRayTracing = 4,
        };

        enum class RayTracingPerformancePreset
        {
            Balanced = 0,
            Performance = 1,
            UltraFast = 2,
        };

        enum class AmbientOcclusionMode
        {
            MaterialOnly = 0,
            RuntimeAOOnly = 1,
            RayTracedAOOnly = 2,
            Hybrid = 3,

            // Backward compatibility aliases.
            SSAOOnly = RuntimeAOOnly,
            SWRTAOOnly = RayTracedAOOnly,
        };

        enum class RuntimeAmbientOcclusionMethod
        {
            SSAO = 0,
            RayTraced = 1,
            // Horizon-based AO in the SSAO pass (GtaoVisibility in SSAO.sir, u_ssaoStability2.y = 1), every backend.
            GTAO = 2,
            // Circular-occluder ray-traced AO in the SSAO pass (CortaoVisibility in SSAO.sir, u_ssaoStability2.y = 2),
            // every backend. Shares GTAO's depth mip atlas and bent-normal output.
            CORTAO = 3,
        };

        // GTAO and CORTAO: the SSAO pass runs one of these kernels, reads the depth mip atlas and can write a bent normal.
        inline bool IsGtaoOrCortao(RuntimeAmbientOcclusionMethod method)
        {
            return method == RuntimeAmbientOcclusionMethod::GTAO || method == RuntimeAmbientOcclusionMethod::CORTAO;
        }

        // Point/spot distance attenuation, shared by every lighting path. Values match
        // PUNCTUAL_FALLOFF_* in Shaders/Shared/Common/PunctualLightFalloff.hlsli.
        enum class PunctualLightFalloff
        {
            LinearSquared = 0,  // saturate(1 - d/r)^2, the legacy raster/DXR curve
            SmoothWindow = 1,   // saturate(1 - (d/r)^2)^2, the legacy SWRT/GI curve
            InverseSquare = 2,  // windowed 1/d^2 (Karis 2013 eq. 9, Filament)
        };

        enum class RayTracingQualityTier
        {
            Full = 0,
            Fast = 1,
            UltraFast = 2,
        };

        enum class SkyboxLoadFormat
        {
            Auto = 0,
            HdrEquirect = 1,
            LdrEquirect = 2,
            CubemapFaces = 3,
        };

        // Opaque geometry is deferred (OpaqueGBuffer -> Lighting) and transparency is
        // forward (TransparentLighting -> TransparentComposite). The former unlit
        // Opaque/Transparent passes were removed along with the raster-shader-mode
        // switch; their values (1 and 3) stay retired so the numbering keeps meaning.
        enum class RenderPassType
        {
            Shadow = 0,
            Lighting = 2,
            TransparentLighting = 4,
            Skybox = 5,
            PostProcess = 6,
            RuntimeAO = 7,
            SSAO = RuntimeAO, // backward compatibility alias
            ProceduralSky = 8,
            TransparentBackfaceDistance = 9,
            TransparentComposite = 10,
            RuntimeAOBlur = 11,
            TransparentSceneColorCopy = 12,
            ScreenSpaceReflection = 13,
            SoftwareReflection = 14,
            SoftwareReflectionComposite = 15,
            OpaqueGBuffer = 16,
            ScreenSpaceReflectionComposite = 17,
            ToonOutline = 18,
        };
    }
}

namespace SasamiEngine { using namespace Renderer::Settings; }
namespace SasamiEngine::inline Renderer { using namespace Settings; }
