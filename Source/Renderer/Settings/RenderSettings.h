#pragma once

#include "Renderer/Effects/StylizedSettings.h"
#include "Renderer/Settings/RendererEnums.h"
#include "Renderer/Settings/RayTracingLimits.h"
#include "Renderer/Settings/SwrtAoDenoiseSettings.h"
#include "Renderer/Settings/AutoExposureSettings.h"
#include <cstdint>

namespace SasamiEngine::inline Renderer::Settings
{
    using GBufferDebugView         = RendererEnums::GBufferDebugView;
    using RenderPathMode           = RendererEnums::RenderPathMode;
    using RayTracingPerformancePreset = RendererEnums::RayTracingPerformancePreset;
    using AmbientOcclusionMode     = RendererEnums::AmbientOcclusionMode;
    using RuntimeAmbientOcclusionMethod = RendererEnums::RuntimeAmbientOcclusionMethod;
    using PunctualLightFalloff      = RendererEnums::PunctualLightFalloff;

    // LF-1 (Kawase, CEDEC 2019 slides 64/68/73/81-84/99): what LensFlare_PS randomises per ghost on
    // top of position/size/circularity/flip. Look values, 0..1.
    struct LensFlareRandomness
    {
        float rotate = 0.0f;     // aperture polygon rotation, up to half a blade sector
        float deform = 0.0f;     // linear stretch along the ghost's radial axis, up to +-60%
        float ringDirection = 0.0f;  // vignetting cut direction turned away from radial, up to +-180 deg
        float ringEdge = 0.0f;   // hard ring at the cut edge (slide 73), on a random subset of ghosts
        float chromatic = 0.0f;  // lateral chromatic aberration: per-channel scale of the aperture field
    };

    using Renderer::Effects::WatercolorSettings;
    using Renderer::Effects::ColorGradingSettings;

    // Temporal upscaler run before the tone map (TemporalUpscaler, render.upscaler). None keeps the
    // tone map's bilinear upsample. Taa is the renderer's own temporal AA (TaaTemporalUpscaler.cpp, meant
    // for render scale 1). XeSS and DLSS are planned (todo199 child tasks).
    enum class TemporalUpscalerKind : uint8_t
    {
        None = 0,
        Fsr = 1,
        Taa = 2,
    };

    // What the split view (DepthSplitRenderPass) shows right of the divider. Values match the mode in
    // DepthSplit_PS.hlsl; SPLIT_VIEW_NAMES is the UI / render.depthsplit spelling of each.
    enum class SplitViewMode : int
    {
        Depth = 0,
        Albedo,
        Normal,
        Roughness,
        Metallic,
        MaterialAO,
        RuntimeAO,
        Emissive,
        SpecularWorkflow,
        ShadingModel,
        Count,
    };
    inline constexpr const char* SPLIT_VIEW_NAMES[] = {
        "depth", "albedo", "normal", "roughness", "metallic", "materialao", "runtimeao", "emissive",
        "specularworkflow", "shadingmodel",
    };
    static_assert(sizeof(SPLIT_VIEW_NAMES) / sizeof(SPLIT_VIEW_NAMES[0]) == static_cast<size_t>(SplitViewMode::Count));

    struct RenderSettings
    {
        float    iblIntensity                                       = 0.0f;
        bool     useTessellation                                    = false;
        bool     tessWireframeEnabled                               = false;
        bool     tessDebugColorsEnabled                             = false;  // flat-shade by per-patch hash color
        // With useTessellation: the opaque GBuffer draw tessellates on AS/MS (PhongTessMeshlet_AS/MS) instead
        // of HS/DS (render.tessellation 2). Wireframe / patch colours, shadows and skinned draws stay HS/DS.
        bool     tessellationMeshShader                             = false;
        // Virtual-geometry cluster path. Default on: measured 13 -> 65 fps on Bistro (Release) with a
        // pixel-identical image at clusterLodThresholdPx = 1. BuildRenderPassExecutionPolicy falls back
        // to the vertex-shader path by itself when the mesh-shader PSOs could not be created.
        bool     useMeshShader                                      = true;
        float    clusterLodThresholdPx                              = 1.0f;  // target screen-space error of the cluster LOD test, pixels
        // Shadow views get their own budget: the unit here is shadow-map texels (the ortho LOD mode
        // feeds projScale = texels per world unit), and shadows are low-frequency and PCF-filtered, so
        // they tolerate far more geometric error than the primary view. Measured on Bistro (Release):
        // Shadow 6.20 -> 3.46 ms at 4 texels, taking the frame from 9.84 ms (102 fps) to ~7.1 ms (~141 fps)
        // while the primary view stays pixel-identical at clusterLodThresholdPx = 1.
        // 2026-09-25: raised 4 -> 8 citing an older "0.00% image difference at 16 texels"
        // measurement. 2026-09-27: REVERTED to 4. A same-camera A/B in Bistro showed the threshold
        // visibly changes the shadow term: at 64 the shadows break into large blocky patches that
        // look like culled cut-outs, and 8 already moves that way. The 0.00% figure came from a
        // viewpoint that did not expose this, and it was taken as sufficient without re-checking.
        // Do not raise this again without an A/B from a viewpoint that shows distant facades.
        float    clusterShadowLodThresholdPx                        = 4.0f;
        // Per-cascade override of clusterShadowLodThresholdPx (index = cascade 0..3); < 0 = use the
        // shared value (`render.shadowlodthreshold c3=16|off`, task 20260903-todo038).
        // 2026-11-12: cascade 3 defaults to 16 (user chose "coarser far cascade, image may change").
        // Bistro overview (20,45,0) yaw 90deg pitch 0.4, distance 80: Shadow.Draw_c3 2.21 -> 0.69 ms,
        // Shadow 4.60 -> 3.03-3.24 ms; back buffer changed>8 0.36% (window-recess shadows on the far
        // facades; at 32 they visibly lighten). Default PBRApp view: back buffer bit-identical.
        // 2026-11-17: cascade 2 defaults to 16 too (user choice). Same overview, c3=16:
        // Shadow.Draw_c2 2.05-2.50 -> 1.01-1.10 ms, back buffer changed>8 0.015% (measured 2026-11-16).
        // Editable in the directional light's Details ("Shadow LOD"); PBRApp.settings.ini keeps the
        // values that differ from these defaults as clusterShadowCascadeLodThresholdPx0..3 (2026-11-16).
        float    clusterShadowCascadeLodThresholdPx[4]              = { -1.0f, -1.0f, 16.0f, 16.0f };
        // Measurement aid: run the cluster-select compute shader for each cascade but skip the
        // ExecuteIndirect that draws the result. The GPU profiler cannot nest scopes, so the
        // Shadow pass reports selection and drawing as one number; comparing that number with
        // this on and off is the only way to split it. Leaves the shadow map empty, so it is a
        // diagnostic, not a rendering mode.
        bool     clusterShadowSelectOnly                            = false;
        bool     clusterSelectStats                                 = false;
        // Virtual-geometry debug view, main camera only: 0 = off, 1 = colour by cluster,
        // 2 = colour by group (the set a DAG level simplifies together). Replaces the GBuffer
        // albedo only, so lighting still runs and the rest of the GBuffer stays valid.
        uint32_t clusterDebugMode                                   = 0u;
        // render.procmesh: a terrain whose vertices and meshlets are generated by an amplification +
        // mesh shader pair, with no CPU-side mesh (ClusterDrawSubmitter::DrawProcedural). GBuffer only.
        bool     proceduralMeshletEnabled                           = false;
        // Native (non-DX12) directional shadow map. `render.nativeshadow <0|1>` toggles it at
        // runtime, which is how the A/B that validated it was run: shadows change 36% of the
        // pixels in the Bistro arcade and the vaults and soffits darken the way a roofed corridor
        // should. Only DirectX 11 consumes it today.
        bool     nativeShadowEnabled                               = true;
        bool     clusterGpuCulling                                  = true; // GPU BVH traversal + ExecuteIndirect for the cluster path (falls back to the CPU-driven path when unsupported)
        bool     clusterOcclusion                                   = false; // VG-a two-pass HZB occlusion on the GPU-driven main-view cluster draw (render.vgocclusion)
        bool     clusterShadowOcclusion                             = false; // the same per directional shadow cascade (render.vgocclusion shadow)
        uint32_t clusterShadowHzbMaxSize                            = 1024;  // cascade HZB level 0 is the map size halved until <= this (render.vgocclusion shadowhzb); 1024 built faster than 512 on Bistro (0.28 vs 0.48 ms for 4 cascades: 16 vs 64 serial loads per copy thread)
        uint32_t clusterRasterMode                                  = 0;    // render.vgraster: 0 = mesh shader (AS/MS), 1 = CPU multithreaded cull + VS, 2 = compute cull + VS ExecuteIndirect (ClusterVertexRaster), 3 = 2 with the cull as a D3D12 work graph
        bool     clusterGpuMainView                                 = true; // GPU-driven (ExecuteIndirect) main-view GBuffer cluster draw; needs clusterGpuCulling's subsystems, falls back to the CPU-driven draw
        uint32_t clusterStreamBudgetGroups                          = 0;    // virtual-geometry residency budget in DAG groups; 0 = unlimited (no streaming)
        RenderPathMode   renderPathMode                            = RenderPathMode::Raster;
        RayTracingPerformancePreset rayTracingPerformancePreset     = RayTracingPerformancePreset::Balanced;
        bool     rayTracingDynamicResolutionEnabled                 = true;
        uint32_t rayTracingMaxBounceCount                          = kDefaultRayTracingBounceCount;
        bool     rasterSoftwareRayTracedDirectionalShadowEnabled    = false;
        bool     rasterSoftwareRayTracedReflectionEnabled           = false;
        bool     rasterScreenSpaceReflectionEnabled                 = false;
        float    ssrMaxDistance                                     = 28.0f;   // world-space ray march distance
        float    ssrThickness                                       = 0.18f;   // view-space depth thickness test
        float    ssrStepCount                                       = 48.0f;   // max ray-march steps
        float    ssrRoughnessCutoff                                 = 0.78f;   // roughness above which SSR fully fades out
        float    ssrRefineSteps                                     = 4.0f;    // binary refinement steps
        float    ssrEdgeFade                                        = 0.075f;  // screen edge fade width
        float    ssrNormalOffset                                    = 0.02f;   // ray origin normal bias
        float    ssrIntensity                                       = 1.0f;    // reflection intensity multiplier
        float    ssrRoughnessBlur                                   = 1.0f;    // hit-radiance blur cone scale (x roughness^2 x hit distance in px); 0 = off (render.ssr blur=)
        bool     rasterSoftwareRayTracedAmbientOcclusionEnabled     = false;
        AmbientOcclusionMode ambientOcclusionMode                  = AmbientOcclusionMode::Hybrid;
        RuntimeAmbientOcclusionMethod runtimeAoMethod              = RuntimeAmbientOcclusionMethod::SSAO;
        bool     swrtUseReSTIR                                      = true;
        // SWRT ReSTIR DI for the raster deferred lighting: one RIS-picked point / spot light per
        // pixel with a traced shadow ray replaces DeferredLighting's point / spot loops (DX12 only).
        bool     rasterSoftwareRayTracedReSTIRLightingEnabled       = false;
        // SWRT ReSTIR GI (Ouyang et al. 2021) for the raster deferred lighting: replaces the GI probe /
        // sky ambient indirect diffuse with one resampled bounce per pixel (render.restirgi, DX12 only).
        bool     rasterSoftwareRayTracedReSTIRGIEnabled             = false;
        bool     restirGITemporal                                   = true;  // reuse last frame's reservoirs
        uint32_t restirGISpatialSamples                             = 4u;    // neighbours per pixel, 0 = none
        uint32_t swrtSamplingMode                                   = 2u;
        uint32_t swrtSamplesPerPixel                                = 2u;
        uint32_t swrtMaxBounces                                     = 2u;
        bool     swrtDenoiserEnabled                                = true;
        float    swrtReflectionTemporalAlpha                        = 0.1f;
        // ReSTIR reflection colour history (CS_ReflectionTemporal on the shaded result). Weight of the
        // current frame while the camera moves; the static weight is swrtReflectionTemporalAlpha.
        bool     swrtReflectionReSTIRTemporal                       = true;
        float    swrtReflectionMotionAlpha                          = 0.25f;
        uint32_t swrtReflectionAtrousIterations                    = 3u;
        float    swrtReflectionAtrousPhiDepth                       = 0.35f;
        bool     volumetricCloudEnabled                             = false;
        float    cloudCover                                         = 0.45f;
        float    cloudDensity                                       = 2.0f;
        float    cloudWindSpeed                                     = 8.0f;
        float    cloudBaseAlt                                       = 1500.0f;
        float    cloudTopAlt                                        = 5000.0f;
        bool     runtimeAoEnabled                                   = true;
        float    runtimeAoRadius                                    = 0.5f;
        float    runtimeAoBias                                      = 0.025f;
        // Measured on Bistro (DX12 raster, SSAO, radius 2.046, exposure at its 1.3 default), by
        // diffing each setting against runtime AO off within one run -- which is bit-exact here,
        // so every number below is signal, not noise. Fraction of the frame that moves by more
        // than 8/255, i.e. visibly:
        //   1.0 -> 14.6%   1.5 -> 19.8%   1.75 -> 23.5%   2.0 -> 25.8%
        //   2.25 -> 27.0%  2.5 -> 27.7%   3.0 -> 28.4%    4.0 -> 29.2%
        // The old default of 1.0 reached only half the occlusion the method can produce, which is
        // why it read as "AO is on but I cannot see it". The curve is ~94% converged at 2.5, and
        // what the remaining headroom buys is depth on pixels that are already dark rather than
        // more occluded area: the worst-pixel darkening is flat from 2.0 to 2.5 (maxAbs 110 ->
        // 120) and then accelerates (3.0 -> 138, 4.0 -> 164), where the foliage interiors and the
        // window reveals visibly crush. 2.5 is the last value before that.
        // Shared with RTAO, where SWRT_AO_CS.hlsl uses it as pow(ao, intensity) rather than as
        // SSAO_PS.hlsl's linear multiplier. Checked there too: 2.5 widens the occluded area
        // (34.8% -> 43.0% of pixels darkened) without deepening the tail (p99.9 drop 56 -> 57),
        // because the exponent leaves ao near 0 and near 1 alone. Re-measure both methods if this
        // value is changed again -- the two mappings do not respond alike.
        float    runtimeAoIntensity                                 = 2.5f;
        // Sky ambient (2026-11-02, Discord "dark areas are far too dark"): with GI off and IBL at 0,
        // indirect diffuse used to be exactly 0, so anything out of the sun went black. This adds
        // the sky's diffuse irradiance from L2 SH (Ramamoorthi & Hanrahan 2001), scaled by AO. The
        // environment's own SH is used when the IBL generator produced one; otherwise a two-colour
        // hemisphere (sky above, ground below) is projected onto SH. 0 restores the old black.
        float    skyAmbientIntensity                                = 0.5f;  // 1.0 desaturated CinemaApp sand (2026-11-02 A/B)
        float    skyAmbientSkyColor[3]                              = { 0.30f, 0.40f, 0.55f };  // by eye
        float    skyAmbientGroundColor[3]                           = { 0.12f, 0.11f, 0.10f };  // by eye
        // SA-2 (2026-11-18): in the same case as the sky ambient (GI off, IBL 0), the environment
        // specular falls back to that sky too: the SH evaluated along the reflection vector (cosine
        // lobe, i.e. a roughness ~1 prefilter) x EnvBRDFApprox (Karis 2014). false = no specular there.
        bool     skyAmbientSpecular                                 = true;
        // 2026-12-09 (task 20261204-sky-ambient-visibility): the sky ambient diffuse / specular is
        // multiplied by the sky visibility a finished GI probe bake stores (GI_SampleProbeSkyVisibility),
        // so roofs and arcades shade it while GI is off. No bake = no change.
        bool     skyAmbientProbeVisibility                          = true;
        // Floor on that visibility, lerp(min, 1, vis) (UE Sky Light Min Occlusion; 2026-12-10, same task):
        // GI off has no bounce light, so vis alone left the Sponza arcade metal near black (FinalLit 55 -> 3).
        // 0.3 is the starting value the task chose; `render.skyambient min=`.
        float    skyAmbientProbeVisibilityMin                       = 0.3f;
        // SA-3c (2026-11-18, task 20261102-todo228): scale on the procedural sky radiance that GI probe
        // rays see on a miss (GI_ProbeUpdate_CS g_skyRadianceScale). 1 = the sky as drawn. Takes
        // effect on the next bake. 2026-11-18 PBRApp A/B (sun 40/57 deg, mean luma of 255, 1/4/8/16):
        // courtyard overview 27/43/59/81 with no clipping, corridor only 11.4/12.4/13.7/15.7 (few
        // probe rays there reach the sky). 4 chosen by eye on the overview.
        float    giSkyRadianceScale                                 = 4.0f;
        float    aoMinOcclusion                                     = 0.1f;  // UE MinOcclusion: 0=full black, >0=min brightness floor
        float    aoDirectLightingStrength                           = 0.5f;  // AO applied to direct lighting (0=indirect only, 1=full, UE-style)
        // Point/spot distance attenuation for every lighting path (raster, DXR, SWRT, GI probes).
        PunctualLightFalloff punctualLightFalloff                   = PunctualLightFalloff::InverseSquare;
        float    runtimeAoThickness                                 = 0.15f;
        uint32_t runtimeAoQuality                                   = 1u;
        // GTAO reads far horizon taps from a depth mip atlas (Hi-Z tracker H4b); render.runtimeao.gtaomips.
        bool     runtimeAoGtaoDepthMips                             = true;
        // GTAO also writes its bent normal for the ambient lighting (H4c); render.runtimeao.bentnormal.
        bool     runtimeAoGtaoBentNormal                            = true;
        uint32_t swrtAoSampleCount                                  = 16u;
        SwrtAoDenoiseSettings swrtAoDenoise{};                      // temporal + a-trous on the SWRT AO
        GBufferDebugView gBufferDebugView                          = GBufferDebugView::FinalLit;
        float    hardwareRayTracingResolutionScale                  = 0.75f;
        bool     vsmBlurEnabled                                     = true;
        float    exposure                                           = 1.3f;    // tone map exposure multiplier (ToneMap_PS.hlsl, pre-ACES)
        // Auto exposure (AutoExposure): while on, the metered exposure replaces `exposure` once the
        // first meter readback arrived. Off by default, so the image is unchanged.
        bool     autoExposure                                       = false;
        AutoExposureSettings autoExposureSettings{};
        // HDR10 (PQ / Rec.2020) swap chain output, DX12 raster path only (ToneMap_PS.hlsl,
        // Dx12GraphicsDeviceInit.cpp). Off by default for two reasons: (1) a display that is not
        // in HDR mode -- or a capture/streaming tool reading the backbuffer as SDR -- shows PQ-encoded
        // values as a washed-out, low-contrast image instead of failing loudly, and (2) ImGui draws
        // its overlay directly onto the tone-mapped backbuffer (RendererFrameGraph.cpp's
        // overlay(*cmdList, GetBackBufferRtv(...))) assuming sRGB, so every UI color goes wrong the
        // moment the backbuffer becomes PQ/Rec.2020. Flip on only for deliberate HDR10 testing.
        bool     enableHdrOutput                                    = false;
        // Paper-white luminance in nits used to scale linear scene colour before the PQ encode
        // (ToneMap_PS.hlsl). 200 nits is the commonly used SDR-equivalent paper-white level for
        // HDR10 UI/graphics content (matches the level most HDR game and OS UI overlays target).
        float    hdrPaperWhiteNits                                  = 200.0f;
        bool     fxaaEnabled                                        = true;
        // God rays (LightShaftRenderPass). Off by default: it is an artistic effect, and the
        // pass samples the tone-mapped image rather than a dedicated occlusion mask, so it
        // wants to be turned on deliberately for a scene with visible sky.
        bool     lightShaftEnabled                                  = false;
        float    lightShaftIntensity                                = 0.35f;
        // Bloom (BloomRenderer, Jimenez 2014 mip chain). Off by default so the golden images keep
        // matching. intensity is the ToneMap_PS lerp weight (learnopengl uses 0.04); radius is the
        // upsample tent radius in UV units (learnopengl's filterRadius, 0.005).
        bool     bloomEnabled                                       = false;
        float    bloomIntensity                                     = 0.04f;
        float    bloomRadius                                        = 0.005f;
        // Lens flare (LensFlareRenderPass). Off by default for the same reason as the shafts.
        bool     lensFlareEnabled                                   = false;
        float    lensFlareIntensity                                 = 2.5f;
        int      lensFlareBladeCount                                = 7;
        // 0 = authored sprite table, 1 = Silicon Studio procedural, 2 = ray traced.
        int      lensFlareMode                                      = 1;
        // LF-1: per-ghost randomness of the procedural mode, 0..1 each (0 = off; all zero = the old image).
        LensFlareRandomness lensFlareRandomness{};
        // W1 watercolor look, off by default (golden images unchanged).
        WatercolorSettings watercolor{};
        // ASC CDL grade after the tone curve (ToneMap_PS), off by default (golden images unchanged).
        ColorGradingSettings colorGrading{};
        // Split view (DepthSplitRenderPass): the final image left of a vertical divider, one GBuffer input
        // of the same frame right of it (depthSplitView, scene depth by default). position = divider x as
        // a fraction of the output width; range = view distance (m) the depth fades to black at, linear
        // from white at the near plane.
        bool     depthSplitEnabled                                  = false;
        float    depthSplitPosition                                 = 0.5f;
        float    depthSplitRange                                    = 50.0f;
        SplitViewMode depthSplitView                                = SplitViewMode::Depth;
        // Temporal upscaling inputs (Docs/Notes/temporal-upscaling-prereqs.md), DX12 raster path only.
        // renderScale: scene targets = output size x this (0.25..1); the tone map upsamples bilinearly
        // to the output and texture mips get a log2(renderScale) bias. temporalJitter: Halton(2,3)
        // sub-pixel offset on the projection every frame. motionVectors: camera motion vectors into
        // MotionVectorRenderPass's target. All off by default, so the image is unchanged.
        float    renderScale                                        = 1.0f;
        bool     temporalJitter                                     = false;
        bool     motionVectors                                      = false;
        // Runs only while temporalJitter and motionVectors are on; replaces the bilinear upsample.
        TemporalUpscalerKind temporalUpscaler                       = TemporalUpscalerKind::None;
    };
}

namespace SasamiEngine { using namespace Renderer::Settings; }
namespace SasamiEngine::inline Renderer { using namespace Settings; }
