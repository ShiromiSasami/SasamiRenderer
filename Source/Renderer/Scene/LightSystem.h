#pragma once

#include "Renderer/Effects/StylizedSettings.h"

#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Resources/RenderPipelineStateCache.h"
#include "Renderer/Scene/ClusteredDecals.h"
#include "Renderer/Scene/LocalShadowAtlas.h"
#include "Renderer/Scene/RenderLightProxy.h"
#include "Renderer/Scene/ShadowMapManager.h"
#include "Renderer/Settings/RendererEnums.h"

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace SasamiEngine::inline Renderer
{
    class GpuTimestampProfiler;
}

namespace SasamiEngine::inline Renderer::Scene
{

    class LightSystem
    {
    public:
        static constexpr uint32_t kDirectionalCascadeCount = 4u;
        using DirectionalLightSettings = RenderDirectionalLight;
        using PointLight = RenderPointLight;
        using SpotLight = RenderSpotLight;
        using AreaLight = RenderAreaLight;
        static constexpr uint32_t kMaxAreaLights = 16u;
        static constexpr uint32_t kMaxIesProfiles = 16u;

        struct FrameResources
        {
            Resource lightCB;
            RhiBufferHandle lightCBHandle{};
            Resource* lightCBCompat = nullptr;
            void* lightCBPtr = nullptr;

            Resource pointLightBuffer;
            Resource spotLightBuffer;
            RhiBufferHandle pointLightBufferHandle{};
            RhiBufferHandle spotLightBufferHandle{};
            Resource* pointLightBufferCompat = nullptr;
            Resource* spotLightBufferCompat = nullptr;
            void* pointLightBufferPtr = nullptr;
            void* spotLightBufferPtr = nullptr;
            UINT pointLightCapacity = 0;
            UINT spotLightCapacity = 0;

            // Area lights (kMaxAreaLights x 64 bytes), bound as the deferred pass root SRV t25.
            Resource areaLightBuffer;
            void* areaLightBufferPtr = nullptr;

            CpuDescriptorHandle pointSrvCpu{};
            CpuDescriptorHandle spotSrvCpu{};
            GpuDescriptorHandle lightSrvTable{};

            // View framework V3-2b-1: the light CB holds one 256-byte-aligned slot per view, so a
            // frame that records two views (Scene + Game) gives each its own camera/cascade data
            // instead of the second view overwriting the first before the GPU reads it.
            static constexpr UINT MAX_VIEWS = 2u;
            UINT lightCbStride = 0;
            UINT viewSlot = 0;

            void* GetLightCBMapped() const
            {
                return lightCBPtr ? static_cast<uint8_t*>(lightCBPtr) + static_cast<size_t>(viewSlot) * lightCbStride : nullptr;
            }

            D3D12_GPU_VIRTUAL_ADDRESS GetLightCBGpuAddress() const
            {
                const Resource* cb = GetLightCBResource();
                return (cb && cb->IsValid())
                    ? cb->GetGPUVirtualAddress() + static_cast<D3D12_GPU_VIRTUAL_ADDRESS>(viewSlot) * lightCbStride
                    : 0;
            }

            Resource* GetLightCBResource()
            {
                return lightCBCompat ? lightCBCompat : &lightCB;
            }

            const Resource* GetLightCBResource() const
            {
                return lightCBCompat ? lightCBCompat : &lightCB;
            }

            Resource* GetPointLightResource()
            {
                return pointLightBufferCompat ? pointLightBufferCompat : &pointLightBuffer;
            }

            Resource* GetSpotLightResource()
            {
                return spotLightBufferCompat ? spotLightBufferCompat : &spotLightBuffer;
            }
        };

        struct ShadowPassContext
        {
            float lightViewProjection[16];
            float cascadeLightViewProjection[kDirectionalCascadeCount][16];
            float cascadeSplitDepths[kDirectionalCascadeCount];
            float cascadeTexelSize[kDirectionalCascadeCount][2];
            float cascadeBlendFraction = 0.1f;
            uint32_t cascadeCount = 1u;
            uint32_t activeCascadeIndex = 0u;
            bool d16Target = false; // true for the spot/point D16_UNORM maps
            // Draw callbacks may switch glTF MASK items to the alpha-tested shadow PSOs (and back to the
            // plain Shadow/ShadowD16 PSO afterwards). Left false for VSM and tessellation passes,
            // which have no alpha-tested variant yet.
            bool allowAlphaMaskPipeline = false;
            // Set on the vertex-path call that follows the cluster callback: draw only the
            // dynamic-vertex items, which have no clusters.
            bool dynamicVerticesOnly = false;
        };

        using AllocateSrvRangeCallback = std::function<bool(UINT count,
                                                            CpuDescriptorHandle& outCpu,
                                                            GpuDescriptorHandle& outGpu)>;
        using DrawShadowCallback = std::function<void(const ShadowPassContext& context)>;

        bool Initialize(IRHIDevice& device, const AllocateSrvRangeCallback& allocateSrvRange);
        bool InitializeFrameResources(FrameResources& frame, const AllocateSrvRangeCallback& allocateSrvRange);
        void ShutdownFrameResources(FrameResources& frame);

        void UpdateFrameLighting(FrameResources& frame,
                                 const float cameraPos[3],
                                 const float cameraPV[16],
                                 bool iblEnabled,
                                 float iblIntensity,
                                 float iblPrefilterMaxMip,
                                 bool hasDiffuseSh,
                                 const float (*diffuseShCoefficients)[3],
                                 RendererEnums::GBufferDebugView debugView,
                                 uint32_t shadowMapWidth,
                                 uint32_t shadowMapHeight,
                                 float reflectionMode,
                                 float reflectionStrength,
                                 uint32_t renderWidth,
                                 uint32_t renderHeight,
                                 bool useStableDirectionalShadowProjection = false);

        void BuildShadowPassContext(ShadowPassContext& outContext,
                                    const float cameraPos[3],
                                    const float cameraPV[16],
                                    uint32_t shadowMapWidth,
                                    uint32_t shadowMapHeight) const;

        void BuildStableDirectionalShadowPassContext(ShadowPassContext& outContext,
                                                     uint32_t shadowMapWidth,
                                                     uint32_t shadowMapHeight) const;

        void ExecuteShadowPass(CommandList* cmdList,
                               FrameResources& frame,
                               RenderPipelineStateCache& pipelineStateCache,
                               DescriptorHeap& srvHeap,
                               const float cameraPos[3],
                               const float cameraPV[16],
                               bool useTessellationPath,
                               bool iblEnabled,
                               float iblIntensity,
                               float iblPrefilterMaxMip,
                               bool hasDiffuseSh,
                               const float (*diffuseShCoefficients)[3],
                               RendererEnums::GBufferDebugView debugView,
                               uint32_t shadowMapWidth,
                               uint32_t shadowMapHeight,
                               float reflectionMode,
                               float reflectionStrength,
                               uint32_t renderWidth,
                               uint32_t renderHeight,
                               const DrawShadowCallback& drawCallback,
                               const DrawShadowCallback& drawSkinnedCallback,
                               bool vsmBlurEnabled = true,
                               const DrawShadowCallback& drawClusterCallback = {});

        // Renders spot-light and point-light (cube) shadow maps. Split out of ExecuteShadowPass
        // so callers that replace only the directional cascade rendering (e.g. SWRT) can still
        // invoke local-light shadow rendering, which must run regardless of the directional path.
        void ExecuteLocalLightShadowPasses(CommandList* cmdList,
                                           FrameResources& frame,
                                           RenderPipelineStateCache& pipelineStateCache,
                                           DescriptorHeap& srvHeap,
                                           bool useTessellationPath,
                                           const DrawShadowCallback& drawCallback,
                                           const DrawShadowCallback& drawSkinnedCallback);

        GpuDescriptorHandle GetShadowSrv()      const { return m_shadowMapManager.GetShadowSrv(); }
        // Pixel size of the raster directional cascade maps (the cluster shadow path converts
        // mesh-space LOD error into shadow-map texels with it).
        UINT GetDirectionalShadowMapSize() const { return m_shadowMapManager.GetShadowMapSize(); }
        // Placement of one cascade in the current texture (size differs per cascade in the atlas).
        const ShadowMapManager::CascadeRect& GetDirectionalCascadeRect(uint32_t cascadeIndex) const
        {
            return m_shadowMapManager.GetCascadeRect(cascadeIndex);
        }
        GpuDescriptorHandle GetSpotShadowSrv()  const { return m_shadowMapManager.GetSpotShadowSrv(); }
        GpuDescriptorHandle GetPointShadowSrv() const { return m_shadowMapManager.GetPointShadowSrv(); }
        GpuDescriptorHandle GetVsmSrv()         const { return m_shadowMapManager.GetVsmSrv(); }
        ShadowMapManager& GetShadowMapManager() { return m_shadowMapManager; }
        const ShadowMapManager& GetShadowMapManager() const { return m_shadowMapManager; }

        // Optional: lets the directional shadow pass record detail GPU scopes (per-cascade
        // clear / static draw / tail) while `render.gputime detail 1` is on. Not owned.
        void SetDetailProfiler(GpuTimestampProfiler* profiler) { m_detailProfiler = profiler; }

        // Lazily creates the raster directional shadow map resources/SRV without rendering into
        // them. Used by Renderer::BuildRenderPassFrameInputs to guarantee a validly-allocated
        // descriptor for ShadowMapTex when the SWRT directional shadow texture is not bound.
        bool EnsureDirectionalShadowResources() { return m_shadowMapManager.EnsureShadowResources(GetWantedDirectionalShadowLayout()); }

        // `render.shadowsourceangle` (task 20261030-todo045 P2): angular diameter of the directional
        // light in degrees for PCSS on the raster cascades (UE's Source Angle, 0.5357 for the sun).
        // 0 keeps the fixed-radius PCF. DX12 deferred / forward PBR only; not saved.
        void SetDirectionalSourceAngleDegrees(float degrees) { m_directionalSourceAngleDegrees = (std::clamp)(degrees, 0.0f, 20.0f); }
        float GetDirectionalSourceAngleDegrees() const { return m_directionalSourceAngleDegrees; }

        // `render.shadowatlas` (task 20260829-todo144). Off keeps the 4096^2 x4 array; on packs the
        // far two cascades at 2048^2 into one atlas. DX12 only (the other backends draw their own
        // shadow maps). VSM modes stay on the array: the moments targets are full-size slices.
        void SetDirectionalShadowAtlasRequested(bool requested) { m_directionalShadowAtlasRequested = requested; }
        bool IsDirectionalShadowAtlasRequested() const { return m_directionalShadowAtlasRequested; }
        ShadowMapManager::DirectionalShadowLayout GetWantedDirectionalShadowLayout() const
        {
            const bool vsm = (m_shadowMode == DirectionalShadowMode::Vsm || m_shadowMode == DirectionalShadowMode::Vsm4);
            return (m_directionalShadowAtlasRequested && !vsm) ? ShadowMapManager::DirectionalShadowLayout::Atlas
                                                               : ShadowMapManager::DirectionalShadowLayout::Array;
        }

        // Records whether the SWRT directional shadow path is active this frame and, if so,
        // whether its texture currently holds trustworthy visibility data. Must be called before
        // UpdateFrameLighting() runs each frame (see Renderer::BuildRenderPassExecutionPolicy and the
        // SWRT shadow callback in RendererPassServices.cpp, which refreshes it after the dispatch);
        // consumed by UpdateFrameLighting() to set the LightCB dirColor.w shadow-source-mode flag.
        void SetDirectionalShadowSourceState(bool useSwrt, bool swrtDataTrustworthy)
        {
            m_directionalShadowSourceMode = !useSwrt ? 0.0f : (swrtDataTrustworthy ? 1.0f : 2.0f);
        }

        using ToonSettings = Renderer::Effects::ToonSettings;
        ToonSettings GetToonSettings() const
        {
            ToonSettings settings{};
            settings.bandCount = m_toonBandCount;
            settings.bandSoftness = m_toonBandSoftness;
            settings.specularThreshold = m_toonSpecularThreshold;
            settings.specularSoftness = m_toonSpecularSoftness;
            settings.rimStrength = m_toonRimStrength;
            settings.rimPower = m_toonRimPower;
            settings.specularIntensity = m_toonSpecularIntensity;
            settings.shadowFloor = m_toonShadowFloor;
            settings.ambientScale = m_toonAmbientScale;
            settings.outlineWidth = m_toonOutlineWidth;
            settings.outlineColor[0] = m_toonOutlineColor[0];
            settings.outlineColor[1] = m_toonOutlineColor[1];
            settings.outlineColor[2] = m_toonOutlineColor[2];
            settings.depthRimWidth = m_toonDepthRimWidth;
            settings.depthRimThreshold = m_toonDepthRimThreshold;
            settings.depthRimStrength = m_toonDepthRimStrength;
            settings.shadowTint[0] = m_toonShadowTint[0];
            settings.shadowTint[1] = m_toonShadowTint[1];
            settings.shadowTint[2] = m_toonShadowTint[2];
            settings.halftoneStrength = m_toonHalftoneStrength;
            settings.halftoneCellPx = m_toonHalftoneCellPx;
            settings.halftoneAngleDeg = m_toonHalftoneAngleDeg;
            settings.halftoneMode = m_toonHalftoneMode;
            return settings;
        }
        // Whether DeferredLighting reads the denoised contact shadow mask this frame (LightCB lightCounts[2]).
        void SetContactShadowMaskActive(bool active) { m_contactShadowMaskActive = active; }
        // Whether DeferredLighting decodes the GTAO bent normal from the runtime AO texture (LightCB runtimeAoParams[0]).
        void SetRuntimeAoBentNormalActive(bool active) { m_runtimeAoBentNormalActive = active; }
        // Screen-space subsurface scattering this frame (LightCB subsurfaceParams): whether the blur runs and
        // the largest scattering radius in metres, and whether the sun is transmitted through thin parts.
        void SetSubsurfaceParams(bool active, float maxRadius, bool transmission)
        {
            m_subsurfaceActive = active;
            m_subsurfaceMaxRadius = maxRadius;
            m_subsurfaceTransmission = transmission;
        }
        // Clustered forward decals (`render.decal clustered`): UpdateFrameLighting bins these into the LightCB
        // each frame. The list is owned by DeferredDecalRenderPass and must outlive the setting; nullptr = off.
        void SetClusteredDecals(const std::vector<DecalDesc>* decals) { m_clusteredDecals = decals; }
        const std::vector<DecalDesc>* GetClusteredDecals() const { return m_clusteredDecals; }
        // Totals from the last UpdateFrameLighting (the last view when there are two).
        ClusteredDecalStats GetClusteredDecalStats() const { return m_clusteredDecalStats; }
        // BRDF-1: directional-light specular approximation bits (1 = visibility, 2 = Fresnel,
        // 16 = neural MLP in place of D * Vis * F, PBR_NeuralBrdf.hlsli; LightCB lightCounts[3]).
        // Neural replaces the whole specular term, so it does not combine with the vis / Fresnel bits.
        void SetDirectionalBrdfApprox(uint32_t bits) { m_directionalBrdfApprox = (bits & 16u) ? 16u : (bits & 3u); }
        uint32_t GetDirectionalBrdfApprox() const { return m_directionalBrdfApprox; }
        // `render.diffuse` (task 20261030-todo045 P10): Burley diffuse instead of Lambert for the
        // directional, point and spot lights of the DX12 deferred / forward PBR paths (LightCB
        // lightCounts[3] bit 64, PBR_BRDF.hlsli DiffuseLobeScale). Area lights stay Lambert; not saved.
        void SetDiffuseBurley(bool enabled) { m_diffuseBurley = enabled; }
        bool IsDiffuseBurley() const { return m_diffuseBurley; }
        // `render.transmission` (task 20261030-todo045 P9 9d): glTF transmission refracted through the thickness and
        // blurred by roughness (true), or the older straight-through copy with its 0.28 surface floor (false). DX12
        // forward / OIT only (LightCB lightCounts[3] bit 512, CookTorranceGGX_PS SampleRoughTransmission); not saved.
        void SetRoughTransmission(bool enabled) { m_roughTransmission = enabled; }
        bool IsRoughTransmission() const { return m_roughTransmission; }
        // Whether DeferredLighting shades point / spot lights from the SWRT ReSTIR texture (t23)
        // instead of its loops this frame (LightCB lightCounts[3] bit 8).
        void SetReSTIRPunctualLightingActive(bool active) { m_restirPunctualLightingActive = active; }
        // Whether DeferredLighting takes its indirect diffuse from the SWRT ReSTIR GI texture (t24)
        // this frame (LightCB lightCounts[3] bit 32).
        void SetReSTIRGIActive(bool active) { m_restirGIActive = active; }
        // Lightmap L2 screen resolve (DeferredLighting t28) this frame: 0 = off, 1 = baked sun
        // visibility (LightCB lightCounts[3] bit 128), 2 = baked sun N.L x visibility (bit 256).
        void SetLightmapSunMode(uint32_t mode) { m_lightmapSunMode = mode; }

        void SetToonSettings(const ToonSettings& settings)
        {
            m_toonBandCount         = (settings.bandCount > 1.0f) ? settings.bandCount : 1.0f;
            m_toonBandSoftness      = settings.bandSoftness;
            m_toonSpecularThreshold = settings.specularThreshold;
            m_toonSpecularSoftness  = settings.specularSoftness;
            m_toonRimStrength       = settings.rimStrength;
            m_toonRimPower          = settings.rimPower;
            m_toonSpecularIntensity = settings.specularIntensity;
            m_toonShadowFloor       = settings.shadowFloor;
            m_toonAmbientScale      = settings.ambientScale;
            m_toonOutlineWidth      = (settings.outlineWidth > 0.0f) ? settings.outlineWidth : 0.0f;
            m_toonOutlineColor[0]   = settings.outlineColor[0];
            m_toonOutlineColor[1]   = settings.outlineColor[1];
            m_toonOutlineColor[2]   = settings.outlineColor[2];
            m_toonDepthRimWidth     = (settings.depthRimWidth > 0.0f) ? settings.depthRimWidth : 0.0f;
            m_toonDepthRimThreshold = (settings.depthRimThreshold > 1e-4f) ? settings.depthRimThreshold : 1e-4f;
            m_toonDepthRimStrength  = settings.depthRimStrength;
            m_toonShadowTint[0]     = (settings.shadowTint[0] > 0.0f) ? settings.shadowTint[0] : 0.0f;
            m_toonShadowTint[1]     = (settings.shadowTint[1] > 0.0f) ? settings.shadowTint[1] : 0.0f;
            m_toonShadowTint[2]     = (settings.shadowTint[2] > 0.0f) ? settings.shadowTint[2] : 0.0f;
            m_toonHalftoneStrength  = (settings.halftoneStrength > 0.0f)
                ? ((settings.halftoneStrength < 1.0f) ? settings.halftoneStrength : 1.0f) : 0.0f;
            m_toonHalftoneCellPx    = (settings.halftoneCellPx > 1.0f) ? settings.halftoneCellPx : 1.0f;
            m_toonHalftoneAngleDeg  = settings.halftoneAngleDeg;
            m_toonHalftoneMode      = (settings.halftoneMode >= 0.5f) ? 1.0f : 0.0f;
        }

        using StylizedPbrSettings = Renderer::Effects::StylizedPbrSettings;
        StylizedPbrSettings GetStylizedPbrSettings() const { return m_stylizedPbr; }
        void SetStylizedPbrSettings(const StylizedPbrSettings& settings)
        {
            m_stylizedPbr = settings;
            m_stylizedPbr.terminatorThreshold = (std::max)(settings.terminatorThreshold, 0.0f);
            m_stylizedPbr.terminatorSoftness = (std::max)(settings.terminatorSoftness, 0.0f);
            m_stylizedPbr.rampBlend = (std::clamp)(settings.rampBlend, 0.0f, 1.0f);
            for (float& c : m_stylizedPbr.shadowColor) {
                c = (std::clamp)(c, 0.0f, 1.0f);
            }
            m_stylizedPbr.rimStrength = (std::clamp)(settings.rimStrength, 0.0f, 4.0f);
            m_stylizedPbr.rimPower = (std::max)(settings.rimPower, 0.5f);
        }

        // Material texture mip bias for temporal upscaling (LightCB u_temporalParams.x); the
        // renderer sets log2(render / output) each frame, 0 at full resolution.
        void SetTextureMipBias(float bias) { m_textureMipBias = bias; }
        float GetTextureMipBias() const { return m_textureMipBias; }

        // SDF face shadow (stage 2): materials flagged SurfaceMaterial::toonFaceShadow replace
        // N.L with a threshold-map lookup driven by the light angle in the face's frame
        // (Genshin-style; refs akasaki1211/sdf_shadow_threshold_map, ChiliMilk/URP_Toon).
        // Kept apart from ToonSettings so toon presets do not reset the face frame.
        // The frame is world-space; ApplicationCore::SetToonHeadFrame moves it with a head bone.
        struct ToonFaceSettings
        {
            bool enabled = false;
            float forward[3] = { 0.0f, 0.0f, -1.0f };
            float right[3] = { 1.0f, 0.0f, 0.0f };
            float softness = 0.02f;
        };
        const ToonFaceSettings& GetToonFaceSettings() const { return m_toonFace; }
        void SetToonFaceSettings(const ToonFaceSettings& settings) { m_toonFace = settings; }

        // Toon hair angel ring: materials flagged SurfaceMaterial::toonHair swap the flat toon
        // highlight for two thresholded Kajiya-Kay bands (Scheuermann 2004). The strand direction
        // is 'up' projected on the shading plane (world-space; SetToonHeadFrame moves it with a head bone).
        struct ToonHairSettings
        {
            bool enabled = false;
            float up[3] = { 0.0f, 1.0f, 0.0f };
            float primaryShift = 0.0f;
            float secondaryShift = 0.2f;
            float primaryWidth = 0.02f;
            float secondaryWidth = 0.05f;
            float primaryStrength = 0.6f;
            float secondaryStrength = 0.3f;
            float softness = 0.005f;
        };
        const ToonHairSettings& GetToonHairSettings() const { return m_toonHair; }
        void SetToonHairSettings(const ToonHairSettings& settings) { m_toonHair = settings; }

        // Front-hair shadow: non-hair toon pixels march toward the light in screen space and are
        // darkened when they pass behind a SurfaceMaterial::toonHair pixel (Genshin-style screen-space
        // hair shadow; a contact-shadow march that only accepts hair as the occluder).
        struct ToonHairShadowSettings
        {
            bool enabled = false;
            float length = 0.04f;
            float thickness = 0.03f;
            float strength = 1.0f;
        };
        // Toon outline method (ToonEdge_PS). Hull = the inverted-hull pass only (old behaviour).
        // Laplacian = screen-space lines: a Laplacian of linear depth and normals finds inner and outer
        // edges, an inner band (silhouette within innerBandPx toward the far side) is laid over it so
        // branches and gaps near the silhouette are covered, and a Fresnel term pow(1 - N.V, power) inside
        // that band sets the band's strength. Both = hull + Laplacian. Lines only touch toon pixels.
        enum class ToonOutlineMode : int { Hull = 0, Laplacian = 1, Both = 2 };
        struct ToonEdgeSettings
        {
            ToonOutlineMode mode = ToonOutlineMode::Hull;
            float depthThreshold = 0.02f;    // relative depth Laplacian (|4d0 - sum d| / d0) that counts as a line
            float normalThreshold = 0.6f;    // |4N0 - sum N| that counts as a line
            float widthPx = 1.0f;            // Laplacian sample distance in pixels (line width)
            float innerBandPx = 2.0f;        // inner band width in pixels (0 = off)
            float fresnelPower = 3.0f;
            float fresnelStrength = 1.0f;    // band strength = Fresnel * strength
        };
        // Inverted-hull width scaling (OL-3). screenSpace keeps the hull a constant number of pixels
        // wide: the world push is widthPx * (world size of one pixel at the vertex's view depth), so it
        // grows in proportion to depth and distant outlines do not thin out. maxWorldWidth caps it
        // (metres, 0 = no cap); a cap thins far lines again (0.05 m left 1.3 px at ~22 m), so it is
        // only for limiting how much thin parts swell far away. Off = the fixed world width
        // (toon outlineWidth). Same idea as MToon's
        // OutlineWidthMode ScreenCoordinates (offset scaled by clip.w), done as a world push so the
        // hull keeps its depth.
        struct ToonOutlineScaleSettings
        {
            bool screenSpace = true;
            float widthPx = 2.0f;
            float maxWorldWidth = 0.0f;
        };
        const ToonOutlineScaleSettings& GetToonOutlineScaleSettings() const { return m_toonOutlineScale; }
        void SetToonOutlineScaleSettings(const ToonOutlineScaleSettings& settings) { m_toonOutlineScale = settings; }

        const ToonEdgeSettings& GetToonEdgeSettings() const { return m_toonEdge; }
        void SetToonEdgeSettings(const ToonEdgeSettings& settings) { m_toonEdge = settings; }

        const ToonHairShadowSettings& GetToonHairShadowSettings() const { return m_toonHairShadow; }
        void SetToonHairShadowSettings(const ToonHairShadowSettings& settings) { m_toonHairShadow = settings; }

        // Head sphere normals: inside a sphere around the head, non-hair toon pixels light with a
        // normal pulled toward (P - centre), so the face shades as one smooth volume instead of
        // following its small creases (the proxy-shape normal edit of Motomura, GDC 2015, done at
        // lighting time instead of authored into the mesh). The blend fades out over the outer 20%
        // of the radius. Only lighting sees it; the GBuffer normal is unchanged.
        struct ToonHeadNormalSettings
        {
            bool enabled = false;
            float center[3] = { 0.0f, 1.45f, 0.0f };
            float radius = 0.13f;
            float blend = 0.8f;
        };
        const ToonHeadNormalSettings& GetToonHeadNormalSettings() const { return m_toonHeadNormal; }
        void SetToonHeadNormalSettings(const ToonHeadNormalSettings& settings) { m_toonHeadNormal = settings; }

        DirectionalLightSettings GetDirectionalLightSettings() const;
        void SetDirectionalLightSettings(const DirectionalLightSettings& settings);

        std::vector<PointLight>& GetPointLights() { return m_pointLights; }
        const std::vector<PointLight>& GetPointLights() const { return m_pointLights; }
        std::vector<SpotLight>& GetSpotLights() { return m_spotLights; }
        const std::vector<SpotLight>& GetSpotLights() const { return m_spotLights; }
        // LTC area lights (task 20261030-todo045 P3, `light.area`). At most kMaxAreaLights are uploaded.
        // DX12 deferred PBR only (forward / transparent and the native backends do not shade them); not saved.
        std::vector<AreaLight>& GetAreaLights() { return m_areaLights; }
        const std::vector<AreaLight>& GetAreaLights() const { return m_areaLights; }
        void SetAreaLightsEnabled(bool enabled) { m_areaLightsEnabled = enabled; }
        bool AreAreaLightsEnabled() const { return m_areaLightsEnabled; }
        // GPU addresses for the deferred pass root SRVs (0 = not created).
        D3D12_GPU_VIRTUAL_ADDRESS GetAreaLightGpuAddress(const FrameResources& frame) const
        {
            return frame.areaLightBuffer.IsValid() ? frame.areaLightBuffer.GetGPUVirtualAddress() : 0;
        }
        D3D12_GPU_VIRTUAL_ADDRESS GetLtcTableGpuAddress() const
        {
            return m_ltcTable.IsValid() ? m_ltcTable.GetGPUVirtualAddress() : 0;
        }
        // IES profiles for point / spot lights (task 20261030-todo045 P10, RenderPointLight::iesProfile). Loads the
        // .ies file once per path and returns its 1-based slot; 0 with *error set when it cannot be read or parsed,
        // or all kMaxIesProfiles slots are used. Results, failures included, are cached by path for the session
        // (an edited file is not reread). Read by the DX12 deferred lighting only (root SRV t27).
        uint32_t LoadIesProfile(const std::string& path, std::string* error = nullptr);
        D3D12_GPU_VIRTUAL_ADDRESS GetIesProfileGpuAddress() const
        {
            return m_iesProfiles.IsValid() ? m_iesProfiles.GetGPUVirtualAddress() : 0;
        }

        // Which spot / point lights get the kMaxSpotShadows / kMaxPointShadows shadow slots
        // (`render.localshadowslots`). ByImportance: lights whose bounds (sphere / cone) touch the camera
        // frustum, ranked by brightness x screen coverage with a bonus for last frame's holders
        // (PlanLocalShadows in LightSystemShadow.cpp). InOrder: the first lights of the list, the behaviour
        // before task 20260825-todo189.
        enum class LocalShadowSlotMode : uint8_t { ByImportance, InOrder };
        LocalShadowSlotMode GetLocalShadowSlotMode() const { return m_localShadowSlotMode; }
        void SetLocalShadowSlotMode(LocalShadowSlotMode mode) { m_localShadowSlotMode = mode; }
        // Shadow slot of point light i (-1 = no shadow). InOrder answers from the index; ByImportance
        // answers from the last UpdateFrameLighting, so a light added since then reads -1.
        int GetPointShadowSlot(size_t lightIndex) const;

        // Spot / point shadows share one atlas with tiles sized by screen coverage (`render.localshadowatlas`,
        // task 20261204-local-shadow-atlas). Off keeps the cap from before the atlas (8 spots / 4 points) and
        // asks every tile for the maximum size, to compare against; the atlas may still shrink those tiles.
        void SetLocalShadowAtlasEnabled(bool enabled) { m_localShadowAtlasEnabled = enabled; }
        bool IsLocalShadowAtlasEnabled() const { return m_localShadowAtlasEnabled; }
        // Last UpdateFrameLighting's plan. Lights without a shadow = overCap + dropped (also logged).
        struct LocalShadowAtlasStats
        {
            uint32_t spotCandidates = 0;    // spot lights in view (all of them in InOrder mode)
            uint32_t spotShadowed = 0;
            uint32_t pointCandidates = 0;
            uint32_t pointShadowed = 0;
            uint32_t overCap = 0;           // beyond kMaxSpotShadows / kMaxPointShadows (or the legacy cap)
            uint32_t dropped = 0;           // did not fit the atlas even at LocalShadowAtlas::kMinTileSize
            uint32_t shrinkSteps = 0;
            uint32_t minTile = 0;           // smallest / largest tile placed (0 = none)
            uint32_t maxTile = 0;
        };
        const LocalShadowAtlasStats& GetLocalShadowAtlasStats() const { return m_localShadowAtlasStats; }
        // Most shadow views (one per spot, six per point) the next frame can render; sizes the camera CB ring.
        size_t GetLocalShadowViewBudget() const;

        // Sky ambient (see RenderSettings::skyAmbientIntensity). Colours are the hemisphere
        // fallback used only when the environment has no diffuse SH.
        // specular: also the environment-specular fallback (SA-2; LightCB lightCounts[3] bit 4).
        // probeVisibility: x the GI probes' sky visibility (LightCB lightCounts[3] bit 1024), floored at
        // probeVisibilityMin (LightCB runtimeAoParams[1]).
        void SetSkyAmbient(float intensity, const float skyColor[3], const float groundColor[3], bool specular,
                           bool probeVisibility, float probeVisibilityMin)
        {
            m_skyAmbientIntensity = intensity < 0.0f ? 0.0f : intensity;
            m_skyAmbientSpecular = specular;
            m_skyAmbientProbeVisibility = probeVisibility;
            m_skyAmbientProbeVisibilityMin = (std::clamp)(probeVisibilityMin, 0.0f, 1.0f);
            for (int i = 0; i < 3; ++i) {
                m_skyAmbientSky[i] = skyColor[i];
                m_skyAmbientGround[i] = groundColor[i];
            }
        }
        // Flat (direction-free) version of the sky ambient: the hemisphere's average, (sky + ground) / 2
        // x intensity. Used as the flat ambient added at ray hits by GI probes and SWRT reflection / ReSTIR,
        // which used to hard-code 0.1 grey (task 20260825-todo185).
        void GetSkyAmbientFlatColor(float out[3]) const
        {
            for (int i = 0; i < 3; ++i) {
                out[i] = 0.5f * (m_skyAmbientSky[i] + m_skyAmbientGround[i]) * m_skyAmbientIntensity;
            }
        }
        // The hemisphere fallback's two radiances x intensity (sky above, ground below). Used by the
        // volumetric clouds as their top / base ambient when the environment has no diffuse SH.
        void GetSkyAmbientHemisphere(float sky[3], float ground[3]) const
        {
            for (int i = 0; i < 3; ++i) {
                sky[i] = m_skyAmbientSky[i] * m_skyAmbientIntensity;
                ground[i] = m_skyAmbientGround[i] * m_skyAmbientIntensity;
            }
        }
        float GetSkyAmbientIntensity() const { return m_skyAmbientIntensity; }

        float GetAoMinOcclusion() const { return m_aoMinOcclusion; }
        void SetAoMinOcclusion(float v)
        {
            if (v < 0.0f) {
                v = 0.0f;
            } else if (v > 1.0f) {
                v = 1.0f;
            }
            m_aoMinOcclusion = v;
        }

        float GetAoDirectLightingStrength() const { return m_aoDirectLightingStrength; }
        void SetAoDirectLightingStrength(float v)
        {
            if (v < 0.0f) {
                v = 0.0f;
            } else if (v > 1.0f) {
                v = 1.0f;
            }
            m_aoDirectLightingStrength = v;
        }

        RendererEnums::PunctualLightFalloff GetPunctualLightFalloff() const { return m_punctualLightFalloff; }
        void SetPunctualLightFalloff(RendererEnums::PunctualLightFalloff v) { m_punctualLightFalloff = v; }

        float GetShadowDistance() const { return m_shadowDistance; }
        void SetShadowDistance(float v)
        {
            if (v < 1.0f) {
                v = 1.0f;
            }
            m_shadowDistance = v;
        }

    private:
        void EnsureLightBuffers(FrameResources& frame, size_t pointCount, size_t spotCount);

        // Renders the directional cascade shadow depth (and VSM moments/blur if enabled).
        // Returns false if shadow resources could not be ensured (mirrors the original
        // ExecuteShadowPass early-return, which also skipped local-light shadow passes).
        bool ExecuteDirectionalShadowPass(CommandList* cmdList,
                                          FrameResources& frame,
                                          RenderPipelineStateCache& pipelineStateCache,
                                          DescriptorHeap& srvHeap,
                                          const float cameraPos[3],
                                          const float cameraPV[16],
                                          bool useTessellationPath,
                                          uint32_t shadowMapWidth,
                                          uint32_t shadowMapHeight,
                                          const DrawShadowCallback& drawCallback,
                                          const DrawShadowCallback& drawSkinnedCallback,
                                          bool vsmBlurEnabled,
                                          const DrawShadowCallback& drawClusterCallback = {});

        IRHIDevice* m_device = nullptr;
        GpuTimestampProfiler* m_detailProfiler = nullptr;

        ShadowMapManager m_shadowMapManager;

        float m_lightYaw = 3.14159265f;  // 180 deg
        float m_lightPitch = 1.55334306f; // 89 deg
        float m_lightDistance = 50.0f;
        float m_lightOrthoHalf = 14.0f;
        float m_lightNear = 30.0f;
        float m_lightFar = 60.0f;
        float m_dirColor[3] = { 1.0f, 1.0f, 1.0f };
        float m_dirIntensity = 1.0f;
        float m_aoMinOcclusion = 0.0f;
        float m_skyAmbientIntensity = 0.0f;
        bool  m_skyAmbientSpecular = true;
        bool  m_skyAmbientProbeVisibility = true;
        float m_skyAmbientProbeVisibilityMin = 0.3f;
        float m_skyAmbientSky[3] = {};
        float m_skyAmbientGround[3] = {};
        float m_aoDirectLightingStrength = 0.5f;
        RendererEnums::PunctualLightFalloff m_punctualLightFalloff = RendererEnums::PunctualLightFalloff::InverseSquare;
        // See SetDirectionalShadowSourceState: 0 = raster cascades, 1 = SWRT (trustworthy),
        // 2 = SWRT enabled but not trustworthy this frame (fallback, unshadowed).
        float m_directionalShadowSourceMode = 0.0f;
        DirectionalShadowMode m_shadowMode = DirectionalShadowMode::Csm4;
        bool m_directionalShadowAtlasRequested = false;

        // Cel shading controls (see LightCBData.h). Global rather than per-material because the
        // GBuffer has no spare channel; a toon style wants one consistent look anyway.
        // Three bands is the classic light / mid / shadow split.
        float m_toonBandCount         = 3.0f;
        float m_toonBandSoftness      = 0.03f;
        float m_toonSpecularThreshold = 0.85f;
        float m_toonSpecularSoftness  = 0.02f;
        float m_toonRimStrength       = 0.25f;
        float m_toonRimPower          = 3.0f;
        float m_toonSpecularIntensity = 0.25f;
        float m_toonShadowFloor       = 0.28f;
        float m_toonAmbientScale      = 0.35f;
        float m_toonOutlineWidth      = 0.02f;
        float m_toonOutlineColor[3]   = { 0.05f, 0.04f, 0.05f };
        float m_toonDepthRimWidth     = 0.0f;
        float m_toonDepthRimThreshold = 0.25f;
        float m_toonDepthRimStrength  = 0.6f;
        float m_toonShadowTint[3]     = { 1.0f, 1.0f, 1.0f };
        float m_toonHalftoneStrength  = 0.0f;
        float m_toonHalftoneCellPx    = 6.0f;
        float m_toonHalftoneAngleDeg  = 45.0f;
        float m_toonHalftoneMode      = 0.0f;
        float m_textureMipBias        = 0.0f;
        ToonFaceSettings m_toonFace{};
        ToonHairSettings m_toonHair{};
        ToonHairShadowSettings m_toonHairShadow{};
        ToonEdgeSettings m_toonEdge{};
        ToonOutlineScaleSettings m_toonOutlineScale{};
        ToonHeadNormalSettings m_toonHeadNormal{};
        StylizedPbrSettings m_stylizedPbr{};
        float m_shadowDistance = 80.0f;
        float m_cascadeDistributionExponent = 2.0f;
        float m_cascadeBlendFraction = 0.1f;
        DirectionalShadowDepthRangeMode m_depthRangeMode = DirectionalShadowDepthRangeMode::Stable;
        float m_shadowDepthBias = 1000.0f;
        float m_shadowSlopeScaleBias = 2.0f;
        float m_shadowNormalBias = 0.02f;
        float m_shadowFarBiasScale = 1.5f;
        float m_directionalSourceAngleDegrees = 0.0f;
        bool  m_contactShadowEnabled = true;
        bool  m_vsmLayered = true;
        bool  m_contactShadowMaskActive = false;
        uint32_t m_lightmapSunMode = 0u;
        bool  m_runtimeAoBentNormalActive = false;
        bool  m_subsurfaceActive = false;
        float m_subsurfaceMaxRadius = 0.0f;
        bool  m_subsurfaceTransmission = false;
        const std::vector<DecalDesc>* m_clusteredDecals = nullptr;
        ClusteredDecalStats m_clusteredDecalStats{};
        bool  m_restirPunctualLightingActive = false;
        bool  m_restirGIActive = false;
        uint32_t m_directionalBrdfApprox = 0;
        bool m_diffuseBurley = false;
        bool m_roughTransmission = true;

        std::vector<PointLight> m_pointLights = { PointLight{} };
        std::vector<SpotLight> m_spotLights;
        std::vector<AreaLight> m_areaLights;
        bool m_areaLightsEnabled = true;
        // Heitz et al. GGX LTC tables (Libraries/ltc), StructuredBuffer<float4> t26: table 1 then table 2.
        Resource m_ltcTable;
        // kMaxIesProfiles x IesProfile::kValueCount floats (StructuredBuffer<float> t27), kept mapped. A slot is
        // written before any light refers to it and never rewritten, so frames in flight never see it change.
        Resource m_iesProfiles;
        float* m_iesProfilesMapped = nullptr;
        uint32_t m_iesProfileCount = 0;
        // path -> slot (0 = failed) and the failure text.
        std::unordered_map<std::string, std::pair<uint32_t, std::string>> m_iesProfileByPath;

        LocalShadowSlotMode m_localShadowSlotMode = LocalShadowSlotMode::ByImportance;
        // This frame's local shadows, set by UpdateFrameLighting: slot -> light index, and
        // light index -> slot (-1 = no shadow).
        std::vector<uint32_t> m_spotShadowLights;
        std::vector<uint32_t> m_pointShadowLights;
        std::vector<int> m_spotShadowSlotOfLight;
        std::vector<int> m_pointShadowSlotOfLight;
        // Atlas tile of each slot (same order as m_spotShadowLights / m_pointShadowLights; a point tile is the
        // edge of one face), and the tile size each light asked for last frame (by light index, 0 = none) for
        // the hysteresis in LocalShadowAtlas::DesiredTileSize.
        bool m_localShadowAtlasEnabled = true;
        std::vector<LocalShadowAtlas::Placement> m_spotShadowTiles;
        std::vector<LocalShadowAtlas::Placement> m_pointShadowTiles;
        std::vector<uint32_t> m_spotShadowDesiredTile;
        std::vector<uint32_t> m_pointShadowDesiredTile;
        LocalShadowAtlasStats m_localShadowAtlasStats{};
        uint32_t m_loggedShadowlessLights = 0;   // overCap + dropped at the last log line

        void PlanLocalShadows(const float cameraPos[3], const float cameraPV[16]);
    };
}

namespace SasamiEngine::inline Renderer { using namespace Scene; }
