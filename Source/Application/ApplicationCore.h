#pragma once

#include "Renderer/Settings/FluidSettings.h"
#include "Renderer/Simulation/DynamicWindSources.h"

#include "Renderer/Graphics/GeneratedIblData.h"

#include "Renderer/Settings/AtmosphereSkySettings.h"

#include "Renderer/Settings/WaterAndAtmosphereSettings.h"

#include "Renderer/Graphics/RenderCameraProxy.h"

#include "Renderer/Graphics/GpuPassTiming.h"

#include "Renderer/Graphics/GIBakeStatus.h"
#include "Renderer/Graphics/RenderFeature.h"
#include "Renderer/Settings/RenderSettings.h"
#include "Renderer/Settings/SsaoStabilitySettings.h"

#include "Renderer/Effects/StylizedSettings.h"
#include "Renderer/Meshes/Mesh.h"

#include <wtypes.h>
#include "IApplication.h"
#include "IAppTools.h"
#include "Application/Viewport/ViewportManager.h"
#include "Application/Viewport/ViewportPresenter.h"
#include "Light/DirectionalLight.h"
#include "Object/SObject.h"
#include "Object/StaticModel.h"
#include "Object/SkinnedModel.h"
#include "Object/PointLight.h"
#include "Object/SpotLight.h"
#include "ECS/EcsRegistry.h"
#include "Renderer/Config/BackendFeatureSupport.h"
#include "Renderer/Config/RayTracingStats.h"
#include "Renderer/GI/ReflectionProbeSettings.h"
#include "Renderer/Particles/FireworkSystem.h"
#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Scene/RenderCameraProxy.h"
#include "Renderer/Settings/RendererEnums.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <optional>
#include <source_location>
#include <vector>

// Foundation layer types: declared in their own namespace so these stay the same entities as
// the definitions, not new SasamiEngine:: types that happen to share a name.
namespace SasamiEngine::inline Common::Boot { class InitTaskScheduler; struct BootStatus; }
// Renderer layer types, for the same reason as the Foundation ones above.
namespace SasamiEngine::inline Renderer { class IRenderNode; class IRenderPass; struct VolumetricFogSettings; using Renderer::Graphics::RenderCameraProxy; }
// The renderer implementation is accessed from Application implementation files.
namespace SasamiEngine::inline Renderer::Runtime { class RenderEngine; }
namespace SasamiEngine::inline Renderer { using Runtime::RenderEngine; }
namespace SasamiEngine::inline Renderer::Voxel { class SceneVoxelization; }

namespace SasamiEngine::inline Application
{
    namespace Loader { class AsyncAssetLoadService; }
    class Camera;
    namespace Boot { class StartupCoordinator; }

}

namespace SasamiEngine::inline Application::Internal { class RendererAccess; }

namespace SasamiEngine::inline Application::Runtime
{
	class ApplicationCore
	{
    public:
        using SkyboxLoadFormat = RendererEnums::SkyboxLoadFormat;
        using RenderPassType = RendererEnums::RenderPassType;
        using RenderPathMode = RendererEnums::RenderPathMode;

        ApplicationCore(UINT width, UINT height, const wchar_t* title, IApplication* game = nullptr);
        ~ApplicationCore();

        int Run();

        // ---- Progressive boot entry points (called only by StartupCoordinator) ----
        // Sequencing lives in StartupCoordinator (Application/Boot); these methods keep
        // ApplicationCore as the single facade over Renderer/ImGui lifetime.
        bool BootCreateRendererCore();                 // Renderer + Renderer::InitializeCore
        bool BootCanRunFrameInfraOnWorker() const;     // backend supportsThreadedResourceCreation
        bool BootInitializeFrameInfrastructure();      // worker-safe when the above is true
        bool BootFinalizeRendererCore();               // FinalizeCoreInitialization + ImGui init
        void BootRegisterDeferredTasks(Common::Boot::InitTaskScheduler& scheduler);
        void BootInvokeGameOnInit();                   // runs the game's OnInit exactly once
        void BootRenderLoadingFrame(const Common::Boot::BootStatus& status); // boot frame + loading UI
        void SetWindowStatusText(const wchar_t* text); // title-bar progress fallback

        void SetGame(IApplication* game) { m_game = game; }
        HWND GetHwnd() const { return m_hwnd; }
        UINT GetWidth() const { return m_width; }
        UINT GetHeight() const { return m_height; }
        float GetDeltaTime() const { return m_deltaTime; }
        // Deterministic capture (G1): a positive value replaces the wall-clock delta with a
        // constant, so time-driven state (animation, particles, sun) depends on the frame count
        // alone. 0 restores the wall clock. Seeded from SASAMI_FIXED_DT at startup.
        void SetFixedDeltaTime(float seconds) { m_fixedDeltaTime = seconds > 0.0f ? seconds : 0.0f; }
        float GetFixedDeltaTime() const { return m_fixedDeltaTime; }
        // Scene frames rendered since boot handed off; lets a capture wait for N frames
        // instead of a wall-clock sleep.
        uint64_t GetSceneFrameCount() const { return m_sceneFrameCount; }
        bool IsBootRunning() const;
        // Logs an [Exit] line with the caller, so a run that ends without an error line can be
        // traced back to whoever asked it to stop (window messages log their own [Exit] lines).
        void RequestQuit(std::source_location where = std::source_location::current());
        void SetGraphicsRuntime(GraphicsRuntime runtime);
        GraphicsRuntime GetGraphicsRuntime() const;
        bool IsRendererReady() const;
        void RenderFrame();
        void RenderFrame(const Camera& camera);
        void ResizeRenderer(UINT width, UINT height);

        // Editor and debug tools (Tools::AppTools from RunApplication), or null when none are installed.
        // Set before Run; ApplicationCore drives them only through IAppTools. Main thread only.
        void SetTools(std::unique_ptr<IAppTools> tools) { m_tools = std::move(tools); }
        IAppTools* GetTools() const { return m_tools.get(); }
        // Stage E1: game / edit / play (EditorModeController in the tools, updated before the app's OnUpdate).
        EditorMode GetEditorMode() const { return m_editorMode; }
        // Records a mode change and forwards it to the app (called by EditorModeController).
        void NotifyEditorModeChanged(EditorMode from, EditorMode to);
        // View framework V1: the view being rendered (Scene = editor camera in Edit, else Game = the
        // main camera). Rebuilt per call. Picking, gizmos, overlays and camera commands go through it.
        EngineViewport GetActiveView() const
        {
            return m_viewports.ActiveView(m_activeCamera, static_cast<float>(m_width), static_cast<float>(m_height));
        }
        Camera* GetViewCamera() const { return GetActiveView().camera; }
        ViewportManager& GetViewportManager() { return m_viewports; }
        const ViewportPresenter& GetViewportPresenter() const { return m_viewportPresenter; }

        DirectionalLight GetDirectionalLight() const;
        void SetDirectionalLight(const DirectionalLight& light);
        bool GetShowDirectionalLightOnSkybox() const;
        void SetShowDirectionalLightOnSkybox(bool enabled);
        float GetDirectionalLightOnSkyboxAngularRadius() const;
        void SetDirectionalLightOnSkyboxAngularRadius(float radians);

        float GetIblIntensity() const;
        void SetIblIntensity(float intensity);
        bool GetUseTessellation() const;
        void SetUseTessellation(bool enabled);
        bool GetTessWireframeEnabled() const;
        void SetTessWireframeEnabled(bool enabled);
        bool GetTessDebugColorsEnabled() const;
        void SetTessDebugColorsEnabled(bool enabled);
        bool  GetVolumetricCloudEnabled() const;
        void  SetVolumetricCloudEnabled(bool enabled);
        float GetCloudCover() const;
        void  SetCloudCover(float v);
        float GetCloudDensity() const;
        void  SetCloudDensity(float v);
        float GetCloudWindSpeed() const;
        void  SetCloudWindSpeed(float v);
        float GetCloudBaseAlt() const;
        void  SetCloudBaseAlt(float v);
        float GetCloudTopAlt() const;
        void  SetCloudTopAlt(float v);
        bool GetDebugProbeGridEnabled() const;
        void SetDebugProbeGridEnabled(bool enabled);
        float GetDebugProbeRadius() const;
        void SetDebugProbeRadius(float radius);
        void RequestGIBake();
        void ResetAndRebakeGI();
        void CancelGIBake();
        float GetGIBakeProgress() const;
        bool IsRenderFeatureSupported(Renderer::Graphics::RenderFeature feature) const;
        const char* RenderFeatureUnsupportedReason(Renderer::Graphics::RenderFeature feature) const;
        std::vector<std::string> GetRenderPassTags() const;
        std::vector<Renderer::Graphics::GpuPassTiming> GetGpuPassTimings() const;
        uint32_t GetGpuTimingLatencyFrames() const;
        Renderer::Settings::RendererEnums::IndirectLightingMethod GetIndirectLightingMethod() const;
        bool SetIndirectLightingMethod(Renderer::Settings::RendererEnums::IndirectLightingMethod method);
        Renderer::Settings::SsaoStabilitySettings GetSsaoStability() const;
        void SetSsaoStability(const Renderer::Settings::SsaoStabilitySettings& settings);
        Renderer::Settings::RenderSettings GetRenderSettings() const;
        void SetRenderSettings(const Renderer::Settings::RenderSettings& settings);
        Renderer::Graphics::GIBakeStatus GetGIBakeStatus() const;
        bool GetGIEnabled() const;
        void SetGIEnabled(bool enabled);
        bool IsGIBaked() const;
        bool IsGIBaking() const;
        bool GetGIContinuousMode() const;
        void SetGIContinuousMode(bool enabled);
        float GetGIIntensity() const;
        void SetGIIntensity(float intensity);
        float GetGIEmaAlpha() const;
        void SetGIEmaAlpha(float alpha);
        bool HasGIProbeData() const;
        float SetProbeGridSpacing(float spacing, uint32_t probeBudget);
        bool SaveGIProbeCache(const std::string& path, uint64_t stateHash);
        bool LoadGIProbeCache(const std::string& path, uint64_t stateHash);
        bool IsGIProbeCacheReady() const;
        struct ProbeGridInfo
        {
            bool initialized;
            uint32_t countX, countY, countZ, totalProbeCount;
            float originX, originY, originZ, spacingX;
        };
        ProbeGridInfo GetProbeGridInfo() const;
        void FitProbeGridToScene(float bMinX, float bMinY, float bMinZ,
                                  float bMaxX, float bMaxY, float bMaxZ,
                                  float margin = 1.0f);
        // World AABB over the loaded scene. False while nothing is loaded yet.
        bool GetSceneWorldBounds(float outMin[3], float outMax[3]) const;
        // Fits the GI probe grid to the whole loaded scene within a probe-count budget.
        bool FitProbeGridToSceneAuto(float margin = 2.0f, std::uint32_t probeBudget = 16384u);
        void ReinsertDebugProbeGrid();
        bool  GetFluidSurfaceEnabled() const;
        void  SetFluidSurfaceEnabled(bool enabled);
        void  SetFluidGridOrigin(float x, float z);
        void  SetFluidCellSize(float cellSize);
        void  SetFluidGridCount(uint32_t countX, uint32_t countZ);
        void  FitFluidToSceneBounds(float minX, float minZ, float maxX, float maxZ, float margin = 1.0f);
        float GetFluidSurfaceHeight() const;
        void  SetFluidSurfaceHeight(float y);
        Renderer::Simulation::DynamicWindSources& GetDynamicWind();
        const Renderer::Simulation::DynamicWindSources& GetDynamicWind() const;
        // The smoke grid's emitter sphere in world space (smoke.emitter).
        void GetSmokeEmitter(float position[3], float& radius) const;
        void SetSmokeEmitter(float x, float y, float z, float radius);
        Renderer::Settings::SmokeBuoyancyMode GetSmokeBuoyancyMode() const;
        void SetSmokeBuoyancyMode(Renderer::Settings::SmokeBuoyancyMode mode);
        bool GetSmokeEnabled() const;
        void SetSmokeEnabled(bool enabled);
        bool GetSmokeEmitterActive() const;
        void SetSmokeEmitterActive(bool enabled);
        float GetSmokeVorticity() const;
        void SetSmokeVorticity(float value);
        uint32_t GetSmokeJacobiIterations() const;
        void SetSmokeJacobiIterations(uint32_t iterations);
        float GetSmokeWindStrength() const;
        void GetSmokeWindVelocity(float velocity[3]) const;
        void SetSmokeWind(float x, float y, float z, float strength);
        uint32_t GetSmokeCountX() const;
        uint32_t GetSmokeCountY() const;
        uint32_t GetSmokeCountZ() const;
        float GetSmokeCellSize() const;
        float GetSmokeOriginX() const;
        float GetSmokeOriginY() const;
        float GetSmokeOriginZ() const;
        bool IsSmokeSolidActive() const;
        Renderer::Settings::FluidCurrentSettings GetFluidCurrentSettings() const;
        void SetFluidCurrentSettings(const Renderer::Settings::FluidCurrentSettings& settings);
        Renderer::Settings::FluidWindWaveSettings GetFluidWindWaveSettings() const;
        void SetFluidWindWaveSettings(const Renderer::Settings::FluidWindWaveSettings& settings);
        Renderer::Settings::WaterFogSettings GetWaterFogSettings() const;
        void SetWaterFogSettings(const Renderer::Settings::WaterFogSettings& settings);
        Renderer::Settings::WaterFogStats GetWaterFogStats() const;
        std::string GetWaterFogError() const;
        Renderer::VolumetricFogSettings GetVolumetricFogSettings() const;
        void SetVolumetricFogSettings(const Renderer::VolumetricFogSettings& settings);
        float GetFluidCurrentScale() const;
        float GetFluidCellSize() const;
        uint32_t GetFluidCountX() const;
        uint32_t GetFluidCountZ() const;
        float GetFluidOriginX() const;
        float GetFluidOriginZ() const;
        static void SampleFluidTargetCurrent(const Renderer::Simulation::DynamicWindSources& winds, const float ambient[3],
                                             float scale, const float point[3], float out[3]);

        float GetFluidWaveSpeed() const;
        void  SetFluidWaveSpeed(float v);
        float GetFluidDamping() const;
        void  SetFluidDamping(float d);
        bool  GetFluidSimEnabled() const;
        void  SetFluidSimEnabled(bool enabled);
        void  InjectFluidSplash(float worldX, float worldZ, float radius = 0.5f, float strength = 1.0f);
        void  ReinsertFluidSurface();

        bool  GetParticlesEnabled() const;
        void  SetParticlesEnabled(bool enabled);
        float GetParticleEmissionRate() const;
        void  SetParticleEmissionRate(float rate);
        float GetParticleGravity() const;
        void  SetParticleGravity(float g);
        float GetParticleDrag() const;
        void  SetParticleDrag(float d);
        void  SetParticleEmitOrigin(float x, float y, float z);
        void  ReinsertParticles();
        bool GetUseMeshShader() const;
        void SetUseMeshShader(bool enabled);
        int GetRenderPathModeIndex() const;
        void SetRenderPathModeIndex(int modeIndex);
        int GetRayTracingPerformancePresetIndex() const;
        void SetRayTracingPerformancePresetIndex(int presetIndex);
        bool GetRayTracingDynamicResolutionEnabled() const;
        void SetRayTracingDynamicResolutionEnabled(bool enabled);
        int GetRayTracingMaxBounceCount() const;
        void SetRayTracingMaxBounceCount(int count);
        bool GetRasterSoftwareRayTracedDirectionalShadowEnabled() const;
        void SetRasterSoftwareRayTracedDirectionalShadowEnabled(bool enabled);
        bool GetRasterSoftwareRayTracedReflectionEnabled() const;
        void SetRasterSoftwareRayTracedReflectionEnabled(bool enabled);
        bool GetRasterScreenSpaceReflectionEnabled() const;
        void SetRasterScreenSpaceReflectionEnabled(bool enabled);
        float GetSSRMaxDistance() const;
        void SetSSRMaxDistance(float v);
        float GetSSRThickness() const;
        void SetSSRThickness(float v);
        float GetSSRStepCount() const;
        void SetSSRStepCount(float v);
        float GetSSRRoughnessCutoff() const;
        void SetSSRRoughnessCutoff(float v);
        float GetSSRRefineSteps() const;
        void SetSSRRefineSteps(float v);
        float GetSSREdgeFade() const;
        void SetSSREdgeFade(float v);
        float GetSSRNormalOffset() const;
        void SetSSRNormalOffset(float v);
        float GetSSRIntensity() const;
        void SetSSRIntensity(float v);
        float GetExposure() const;
        void SetExposure(float v);
        bool GetRasterSoftwareRayTracedAmbientOcclusionEnabled() const;
        void SetRasterSoftwareRayTracedAmbientOcclusionEnabled(bool enabled);
        int GetAmbientOcclusionModeIndex() const;
        void SetAmbientOcclusionModeIndex(int modeIndex);
        int GetRuntimeAOMethodIndex() const;
        void SetRuntimeAOMethodIndex(int methodIndex);
        bool GetRuntimeAOEnabled() const;
        void SetRuntimeAOEnabled(bool enabled);
        float GetRuntimeAORadius() const;
        void SetRuntimeAORadius(float radius);
        float GetRuntimeAOBias() const;
        void SetRuntimeAOBias(float bias);
        float GetRuntimeAOIntensity() const;
        void SetRuntimeAOIntensity(float intensity);
        float GetRuntimeAOThickness() const;
        void SetRuntimeAOThickness(float thickness);
        int GetRuntimeAOQualityIndex() const;
        void SetRuntimeAOQualityIndex(int qualityIndex);
        int GetSwrtAoSampleCount() const;
        void SetSwrtAoSampleCount(int count);
        bool GetVsmBlurEnabled() const;
        void SetVsmBlurEnabled(bool enabled);
        float GetSkyAmbientIntensity() const;
        void  SetSkyAmbientIntensity(float v);
        // BRDF-1 directional specular bits (`render.brdf`): 0 exact, 1 / 2 / 3 approximations, 16 neural MLP.
        uint32_t GetDirectionalBrdfApprox() const;
        void SetDirectionalBrdfApprox(uint32_t bits);
        float GetAoMinOcclusion() const;
        void  SetAoMinOcclusion(float v);
        float GetAoDirectLightingStrength() const;
        void  SetAoDirectLightingStrength(float v);
        bool GetSwrtUseReSTIR() const;
        void SetSwrtUseReSTIR(bool useReSTIR);
        int  GetSwrtSamplingMode() const;
        void SetSwrtSamplingMode(int mode);
        int  GetSwrtSamplesPerPixel() const;
        void SetSwrtSamplesPerPixel(int n);
        int  GetSwrtMaxBounces() const;
        void SetSwrtMaxBounces(int n);
        bool GetSwrtDenoiserEnabled() const;
        void SetSwrtDenoiserEnabled(bool enabled);
        int  GetSwrtReflectionAtrousIterations() const;
        void SetSwrtReflectionAtrousIterations(int n);
        bool IsHardwareRayTracingSupported() const;
        // Backend/GPU feature availability, for greying out controls the current backend cannot run.
        RayTracingStats GetRayTracingStats() const;
        int GetGBufferDebugViewIndex() const;
        void SetGBufferDebugViewIndex(int modeIndex);
        void CycleGBufferDebugView(int delta = 1);

        void SetBloomEnabled(bool enabled);
        void SetBloomIntensity(float intensity);
        bool SetFoamSpriteCapacity(uint32_t count);
        void ClearOceanSurfaceMesh();
        void ClearFoamSprites();
        bool SetSkyStarCatalog(const std::vector<float>& packed);
        bool SetOceanSurfaceMesh(const Renderer::Meshes::Vertex* vertices, size_t vertexCount, const uint32_t* indices, size_t indexCount);
        bool UpdateOceanSurfaceVertices(const Renderer::Meshes::Vertex* vertices, size_t count);
        bool HasOceanSurfaceMesh() const;
        bool IsOceanSurfaceInGraph() const;
        bool UpdateFoamSprites(const Renderer::Meshes::Vertex* vertices, size_t count, uint32_t liveGrains);
        // Fireworks (FireworkSystem): stepped every OnUpdate; their stars are drawn as sprites and their
        // representative lights are appended to the scene's point lights each frame (scene lights first).
        FireworkSystem& Fireworks() { return m_fireworks; }
        const FireworkSystem& Fireworks() const { return m_fireworks; }
        Renderer::Settings::FoamThicknessSettings GetFoamThicknessComposite() const;
        void SetFoamThicknessComposite(const Renderer::Settings::FoamThicknessSettings& settings);
        Renderer::Settings::OceanSurfaceShading GetOceanSurfaceShading() const;
        void SetOceanSurfaceShading(const Renderer::Settings::OceanSurfaceShading& settings);
        void SetSkyboxHdrEquirectData(std::vector<float> pixels, uint32_t width, uint32_t height);
        void SetSkyboxLoadFormat(SkyboxLoadFormat format);
        void RefreshEnvironmentAssets();
        Renderer::Settings::AtmosphereSkySettings GetAtmosphereSky() const;
        Renderer::Settings::AtmosphereSkyStats GetAtmosphereSkyStats() const;
        void SetAtmosphereSky(const Renderer::Settings::AtmosphereSkySettings& settings);
        Renderer::Settings::UnderwaterSettings GetUnderwaterSettings() const;
        bool SetUnderwaterSettings(const Renderer::Settings::UnderwaterSettings& settings);
        bool IsUnderwaterInGraph() const;
        void SetOceanSurfaceRippleParams(const Renderer::Settings::OceanRippleParams& params);
        bool UpdateOceanSurfaceRipples(const float* slopes, uint32_t resolution);
        bool UpdateOceanSurfaceHeights(const float* heights, uint32_t side, float originX, float originZ, float cellSize);
        Renderer::Settings::AerialPerspectiveSettings GetAerialPerspectiveSettings() const;
        void SetAerialPerspectiveSettings(const Renderer::Settings::AerialPerspectiveSettings& settings);
        void AdoptPregeneratedIbl(Renderer::Graphics::GeneratedIblData&& data);
        bool SetStaticMeshDrawIndexCount(size_t meshIndex, size_t count);
        bool UpdateStaticMeshDynamicVertices(size_t meshIndex, const Renderer::Meshes::Vertex* vertices, size_t vertexCount, size_t firstVertex, size_t count);
        bool SubmittedMeshHasVertexCount(size_t meshIndex, size_t count) const;
        static bool GenerateHdrIblData(const std::vector<float>& pixels, uint32_t width, uint32_t height,
                                       Renderer::Graphics::GeneratedIblData& out);

        bool LoadSkybox(const std::string& resourcePath, SkyboxLoadFormat format = SkyboxLoadFormat::Auto);
        // HDR-equirect skyboxes: decode + IBL generation run on a JobSystem worker and the
        // sky/IBL pop in when ready. Non-HDR formats fall back to the synchronous LoadSkybox.
        bool LoadSkyboxAsync(const std::string& resourcePath, SkyboxLoadFormat format = SkyboxLoadFormat::Auto);
        Loader::AsyncAssetLoadService& GetAssetLoadService();
        std::vector<RenderPassType> GetRenderPassSequence() const;
        void SetRenderPassSequence(const std::vector<RenderPassType>& sequence);
        bool AddRenderNode(const std::shared_ptr<IRenderNode>& renderNode);
        void SetRenderNodePreset(const std::shared_ptr<IRenderNode>& renderNode);
        void UseDefaultRenderNodePreset();
        // Default preset plus the toon outline pass. Opt-in: the outline is not part of
        // the default sequence, so other samples pay nothing for it.
        void UseToonRenderNodePreset();
        Renderer::Effects::ToonSettings GetToonSettings() const;
        void SetToonSettings(const Renderer::Effects::ToonSettings& settings);
        // World-space head reference shared by the toon face (forward / right), hair (up) and head
        // sphere (centre), e.g. from a head bone every frame. Enable flags, radius and the other
        // values stay as set (toon.face / toon.hair / toon.headnormal).
        void SetToonHeadFrame(const float center[3], const float forward[3], const float right[3], const float up[3]);
        Renderer::Effects::WatercolorSettings GetWatercolorSettings() const;
        void SetWatercolorSettings(const Renderer::Effects::WatercolorSettings& settings);
        Renderer::Effects::StylizedPbrSettings GetStylizedPbrSettings() const;
        void SetStylizedPbrSettings(const Renderer::Effects::StylizedPbrSettings& settings);
        Renderer::Effects::ColorGradingSettings GetColorGradingSettings() const;
        void SetColorGradingSettings(const Renderer::Effects::ColorGradingSettings& settings);
        Renderer::Effects::SkyGradientSettings GetSkyGradientSettings() const;
        void SetSkyGradientSettings(const Renderer::Effects::SkyGradientSettings& settings);
        size_t FindSubmittedMesh(const Renderer::Meshes::Mesh& topology) const;
        bool UpdateSubmittedMeshVertices(size_t meshIndex, const Renderer::Meshes::Mesh& mesh);
        bool AddRenderPass(const std::shared_ptr<IRenderPass>& renderPass);
        bool AddRenderPassBefore(std::string_view targetTag, const std::shared_ptr<IRenderPass>& renderPass);
        bool AddRenderPassAfter(std::string_view targetTag, const std::shared_ptr<IRenderPass>& renderPass);
        bool ReplaceRenderPass(std::string_view targetTag, const std::shared_ptr<IRenderPass>& renderPass);
        void ClearRenderPasses();

        template<typename TObject, typename... TArgs>
        TObject* CreateObject(TArgs&&... args)
        {
            static_assert(std::is_base_of_v<SObject, TObject>, "TObject must derive from SObject.");

            std::unique_ptr<TObject> object = std::make_unique<TObject>(std::forward<TArgs>(args)...);
            if (!object) {
                return nullptr;
            }

            TObject* created = object.get();
            created->m_id = m_nextObjectId++;
            m_objects.push_back(std::move(object));
            RegisterObjectInEcs(created);
            m_objectsDirty = true;
            return created;
        }

        StaticModel* CreateStaticModel()
        {
            return CreateObject<StaticModel>();
        }
        SkinnedModel* CreateSkinnedModel()
        {
            return CreateObject<SkinnedModel>();
        }
        PointLight* CreatePointLightObject() { return CreateObject<PointLight>(); }
        SpotLight* CreateSpotLightObject() { return CreateObject<SpotLight>(); }
        std::vector<PointLight*> GetPointLightObjects() const;
        std::vector<SpotLight*> GetSpotLightObjects() const;
        std::vector<StaticModel*> GetStaticModels() const;
        std::vector<SkinnedModel*> GetSkinnedModels() const;
        std::vector<Camera*> GetCameraObjects() const;
        bool SaveScene(const std::string& path) const;
        bool LoadScene(const std::string& path);

        // --- Debug screenshot -------------------------------------------------------
        // Queues a capture of the renderer's back buffer. `path` is UTF-8 and is resolved
        // to an absolute path (returned via outResolvedPath) so the caller is told exactly
        // where the file will appear regardless of the process's working directory.
        // The capture completes during a later frame; poll PollScreenshotResult for it.
        bool RequestScreenshot(const std::string& path, std::string& outResolvedPath);
        // True once the queued capture finished, with `outMessage` describing the outcome.
        bool PollScreenshotResult(std::string& outMessage);
        // Queues a dump of an intermediate render target (e.g. "gbuffer.albedo") to a PNG.
        // `path` is UTF-8 and is resolved the same way as RequestScreenshot. Returns an
        // empty string when the request was accepted, or an error message otherwise.
        // Shares the same pending slot as RequestScreenshot; poll PollScreenshotResult
        // for completion.
        std::string RequestTargetDump(const std::string& name, const std::string& path);
        // Non-destructive: applies [camera]/[directional_light]/[point_light]/[spot_light]
        // onto existing objects without clearing the scene. [reflection_probe] sections, if any,
        // replace the renderer's probes (see m_pendingSceneProbes). Ignores [static_model] and
        // unknown sections. Intended for restoring saved view/light state at startup.
        bool ApplyCameraAndLights(const std::string& path);
        Camera* CreateCameraObject();
        bool SetMainCamera(Camera* camera);
        // The app's (game) camera. In EditorMode::Edit the frame is rendered from the editor camera
        // instead; use GetViewCamera / GetViewCameraProxy for what is on screen.
        Camera* GetMainCamera() const { return m_activeCamera; }
        // Proxy of the active view's camera, refreshed after OnUpdate.
        const RenderCameraProxy& GetViewCameraProxy() const { return m_activeCameraProxy; }
        Camera* GetActiveCamera() const { return m_activeCamera; }
        // Deleting an object turns its children into roots.
        bool DeleteObject(SObject* object);
        void ClearObjects();
        SObject* FindObjectById(uint64_t id) const;
        // nullptr parent makes `child` a root. False (nothing changed) when either is not a live object or the
        // link would make `child` its own ancestor.
        bool SetObjectParent(SObject* child, SObject* parent);
        // Row-major, row-vector world transform: the object's local transform times every ancestor's, child
        // first. Local is the MeshComponent matrix for models, the TransformComponent position for lights and
        // cameras (their rotation is not inherited), identity otherwise. Applied when drawing static models and
        // placing point / spot lights; skinned models and cameras ignore their parent.
        void ComputeWorldMatrix(const SObject& object, float outWorld[16]) const;
        // Bumped by every ClearObjects. Raw SObject pointers a game keeps across frames are
        // dangling once it changes -- LoadScene clears and rebuilds the scene from the
        // debug pipe while the game still holds its camera and model pointers.
        uint64_t GetSceneGeneration() const { return m_sceneGeneration; }
        void InvalidateRenderObjects() { m_objectsDirty = true; }

    private:
        friend class Internal::RendererAccess;
        const BackendFeatureSupport& GetFeatureSupport() const;

        using EntityId = EcsRegistry::EntityId;
        struct ObjectRefComponent
        {
            SObject* object = nullptr;
        };

        bool InitializeRenderer();
        // Shared by InitializeRenderer/BootFinalizeRendererCore: stands up ImGui's renderer
        // backend (or falls back to platform-only input) and, if it succeeds, wires the
        // resulting overlay recorder into the renderer.
        bool InitializeUIOverlay();
        void ShutdownRenderer();
        // Shared by RequestScreenshot/RequestTargetDump: resolves `path` to an absolute
        // path (falling back to the input path if resolution fails) and ensures a ".png"
        // extension, returning both the UTF-8 and wide-string forms. False if `path` is empty.
        static bool ResolveCapturePath(const std::string& path, std::string& outResolvedPath, std::wstring& outWidePath);
        void RenderFrameInternal(const RenderCameraProxy& cameraProxy);
        bool UpdateMainCameraProxy();
        void SyncModelsToRenderer(RenderEngine& renderer);
        void SyncSkinnedModelsToRenderer(RenderEngine& renderer);
        void SyncLightObjectsToRenderer(RenderEngine& renderer) const;
        void TickFireworks(float deltaTime);
        void RegisterObjectInEcs(SObject* object);
        void UnregisterObjectInEcs(SObject* object);
        // False for a root (outParentWorld untouched), else the parent's world transform.
        bool ComputeParentWorld(const SObject& object, float outParentWorld[16]) const;
        // LoadScene: takes a scene file's `id`; false (logged, nothing changed) when it is 0 or already taken.
        bool AdoptSceneObjectId(SObject& object, uint64_t id);
        void OnInit();
        void OnUpdate(float deltaTime);
        void OnRender();
        void OnDestroy();

    private:
        static LRESULT CALLBACK WindowProccessStatic(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
        LRESULT WindowProccess(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

        HWND m_hwnd;
        UINT m_width;
        UINT m_height;
        const wchar_t* m_title;
        bool m_running;

        IApplication* m_game;
        std::unique_ptr<Loader::AsyncAssetLoadService> m_assetLoadService;
        std::unique_ptr<Boot::StartupCoordinator> m_startup;
        std::unique_ptr<RenderEngine> m_renderer;
        // Declared after m_renderer so they are destroyed first: the voxelizer owns GPU resources.
        std::unique_ptr<Renderer::Voxel::SceneVoxelization> m_sceneVoxelization;
        std::unique_ptr<IAppTools> m_tools;
        EditorMode m_editorMode = EditorMode::Game;
        ViewportManager m_viewports;
        ViewportPresenter m_viewportPresenter;
        GraphicsRuntime m_graphicsRuntime = GetBuildDefaultGraphicsRuntime();
        float m_deltaTime = 0.0f;
        float m_fixedDeltaTime = 0.0f;
        uint64_t m_sceneFrameCount = 0;
        std::vector<std::unique_ptr<SObject>> m_objects;
        uint64_t m_nextObjectId = 1; // SObject::GetId; not reset by ClearObjects
        EcsRegistry m_ecsRegistry;
        std::unordered_map<SObject*, EntityId> m_objectEntityMap;
        Camera* m_activeCamera = nullptr;
        RenderCameraProxy m_activeCameraProxy{};
        bool m_objectsDirty = false;
        // Parent world transform each parented static model was last submitted with (SyncModelsToRenderer).
        std::unordered_map<const SObject*, std::array<float, 16>> m_submittedParentWorlds;
        uint64_t m_sceneGeneration = 0;
        // RP-2: [reflection_probe] sections of the last loaded scene. Handed to the renderer (which then
        // captures them) once it is ready and no asset load is in flight, so the captures see the
        // finished scene. nullopt = nothing to apply.
        std::optional<std::vector<ReflectionProbeSettings>> m_pendingSceneProbes;
        void ApplyPendingSceneProbes();
        FireworkSystem m_fireworks;
        std::vector<Renderer::Meshes::Vertex> m_fireworkVertices;
        uint32_t m_fireworkLiveSprites = 0;        // sprites the renderer drew last; 0 once cleared
        uint32_t m_fireworkCapacityTried = 0;      // sprite capacity last asked of the renderer
		};
}
namespace SasamiEngine::inline Application { using namespace Runtime; }
