#pragma once

#include "Renderer/Settings/WaterAndAtmosphereSettings.h"

#include "Renderer/Graphics/GIBakeStatus.h"
#include "Renderer/Runtime/ViewOutputTarget.h"
#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Config/BackendFeatureSupport.h"
#include "Renderer/Config/RayTracingStats.h"
#include "Renderer/Config/RenderFeatureSettings.h"
#include "Renderer/Resources/RenderTargetPool.h"
#include "Renderer/RayTracing/RayTracingSystem.h"
#include "Renderer/Scene/SceneSubmitter.h"
#include "Renderer/RenderGraph/RenderGraph.h"
#include "Renderer/VirtualGeometry/ClusterDrawSubmitter.h"
#include "Renderer/Frame/RenderFrameOrchestrator.h"
#include "Renderer/Passes/Core/RenderPassBuilder.h"
#include "Renderer/Frame/RendererFrameCoordinator.h"
#include "Renderer/Resources/RenderPipelineStateCache.h"
#include "Renderer/Passes/PostProcess/BloomRenderer.h"
#include "Renderer/Passes/PostProcess/AutoExposure.h"
#include "Renderer/Passes/Core/RenderPassConstants.h"
#include "Renderer/Scene/RenderCameraProxy.h"
#include "Renderer/Resources/SrvDescriptorAllocator.h"
#include "Renderer/Scene/CameraState.h"
#include "Renderer/Passes/Core/RenderPassRegistry.h"
#include "Renderer/Scene/RenderProxy.h"
#include "Renderer/Scene/MeshBuffer.h"
#include "Renderer/Scene/SkinnedMeshBuffer.h"
#include "Renderer/Scene/DrawCommandBuilder.h"
#include "Renderer/VirtualGeometry/ClusterFrameUpdate.h"
#include "Renderer/VirtualGeometry/ClusterGpuCulling.h"
#include "Renderer/VirtualGeometry/ClusterVertexRaster.h"
#include "Renderer/VirtualGeometry/ClusterHzb.h"
#include "Renderer/VirtualGeometry/ClusterInstanceBuffer.h"
#include "Renderer/VirtualGeometry/ClusterMaterialTable.h"
#include "Renderer/VirtualGeometry/ClusterResidencyManager.h"
#include "Renderer/VirtualGeometry/ClusterPagePool.h"
#include "Renderer/VirtualGeometry/ClusterStreamingFeedback.h"
#include "Renderer/Passes/Debug/DebugVisualizationSystem.h"
#include "Renderer/Passes/Fluid/OceanSurfaceRenderPass.h"
#include "Renderer/Passes/Fluid/OceanSurfaceHeightField.h"
#include "Renderer/Passes/Fluid/FoamSpriteRenderPass.h"
#include "Renderer/Settings/SsaoStabilitySettings.h"
#include "Renderer/Passes/Fluid/UnderwaterRenderPass.h"
#include "Renderer/Passes/Fluid/ParticleVolumeRenderPass.h"
#include "Renderer/Fluid/SmokeVolumeSim.h"
#include "Renderer/Fluid/DynamicWindSources.h"
#include "Renderer/Fluid/FluidHeightfieldSim.h"
#include "Renderer/Fluid/WaterFogSheet.h"
#include "Renderer/Fluid/WindHazeField.h"
#include "Renderer/Fluid/VoxelWindFieldBinding.h"
#include "Renderer/Particles/ParticleSystem.h"
#include "Renderer/Crowd/CrowdSystem.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"
#include "Renderer/GI/GlobalIlluminationSystem.h"
#include "Renderer/GI/ReflectionProbeSystem.h"
#include "Renderer/Scene/Skybox.h"
#include "Renderer/Scene/LightSystem.h"
#include "Renderer/Settings/RendererEnums.h"
#include "Renderer/Runtime/RendererReadyState.h"
#include "Renderer/Runtime/RenderEnginePasses.h"
#include "Renderer/Capture/TextureCapture.h"
#include "Renderer/Profiling/GpuTimestampProfiler.h"
#include <array>
#include <functional>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// Foundation layer types: declared in their own namespace so these stay the same entities as
// the definitions, not new SasamiEngine:: types that happen to share a name.
namespace SasamiEngine::inline Common::Boot { class InitTaskScheduler; }
namespace SasamiEngine::inline Renderer::Fluid { class GpuIsoSurfaceExtractor; }
namespace SasamiEngine::inline Renderer::SurfaceCache
{
    struct SurfaceCacheScene;
    struct SurfaceCacheSunSettings;
    class GpuSurfaceCacheSunLighter;
}
namespace SasamiEngine::inline Renderer::Lightmap { struct LightmapScene; }
namespace SasamiEngine::inline Renderer
{
    namespace Scene { class SceneSynchronizer; }
    using Scene::SceneSynchronizer;
    namespace Scene { class EnvironmentManager; }
    using Scene::EnvironmentManager;
}
namespace SasamiEngine::inline Renderer
{
    using Renderer::Settings::AerialPerspectiveSettings;
    class FroxelFogVolume;
    struct VolumetricFogSettings;
    struct GaussianSplatData;
}

namespace SasamiEngine::inline Renderer::Runtime
{
    class D3D12CommandListRhiEncoder;
    struct FrameRenderContext;

    class RenderEngine
    {
    public:

#pragma region using define

        using GBufferDebugView = RendererEnums::GBufferDebugView;
        using RenderPathMode = RendererEnums::RenderPathMode;
        using RayTracingPerformancePreset = RendererEnums::RayTracingPerformancePreset;
        using RayTracingQualityTier = RendererEnums::RayTracingQualityTier;
        using RuntimeAmbientOcclusionMethod = RendererEnums::RuntimeAmbientOcclusionMethod;
        using SkyboxLoadFormat = RendererEnums::SkyboxLoadFormat;
        using RenderPassType = RendererEnums::RenderPassType;

        using DirectionalLightSettings = LightSystem::DirectionalLightSettings;
        using PointLight = LightSystem::PointLight;
        using SpotLight = LightSystem::SpotLight;

        using RenderProxy        = SasamiEngine::Renderer::RenderProxy;
        using SkinnedRenderProxy = SasamiEngine::Renderer::SkinnedRenderProxy;

        using OverlayRenderCallback = std::function<void(CommandList&, CpuDescriptorHandle)>;
        // Records extra compute work into the frame's graphics encoder after the built-in simulations
        // (DX12 frame path only; not called on native backends or when the graph did not execute).
        using FrameComputeHook = std::function<void(IRhiCommandEncoder&)>;
        // One hook per user, called in this order.
        enum class FrameComputeHookSlot : uint32_t { WindEffects, ParticleCharacter, Count };
        using PhaseCompletionMode = RenderGraph::PhaseCompletionMode;
        using PhaseCompletionCallback = std::function<bool(const RenderPassContextView&)>;

        using RayTracingStats = SasamiEngine::Renderer::RayTracingStats;

        using PassHandle = RenderPassRegistry::PassHandle;
        using NodeHandle = RenderPassRegistry::NodeHandle;

        using GIBakeState = Renderer::Graphics::GIBakeState;
        using GIBakeStatus = Renderer::Graphics::GIBakeStatus;
        static constexpr uint32_t GI_BVH_MISSING_SWRT_NOT_INITIALIZED = Renderer::Graphics::GI_BVH_MISSING_SWRT_NOT_INITIALIZED;
        static_assert(GI_BVH_MISSING_SWRT_NOT_INITIALIZED == GpuSoftwareRayTracer::BvhGpuAddresses::MISSING_SWRT_NOT_INITIALIZED);
        static constexpr uint32_t GI_BVH_MISSING_BVH_NODES = Renderer::Graphics::GI_BVH_MISSING_BVH_NODES;
        static_assert(GI_BVH_MISSING_BVH_NODES == GpuSoftwareRayTracer::BvhGpuAddresses::MISSING_BVH_NODES);
        static constexpr uint32_t GI_BVH_MISSING_TRIANGLES = Renderer::Graphics::GI_BVH_MISSING_TRIANGLES;
        static_assert(GI_BVH_MISSING_TRIANGLES == GpuSoftwareRayTracer::BvhGpuAddresses::MISSING_TRIANGLES);
        static constexpr uint32_t GI_BVH_MISSING_MESH_INFO = Renderer::Graphics::GI_BVH_MISSING_MESH_INFO;
        static_assert(GI_BVH_MISSING_MESH_INFO == GpuSoftwareRayTracer::BvhGpuAddresses::MISSING_MESH_INFO);
        static constexpr uint32_t GI_BVH_MISSING_INSTANCES = Renderer::Graphics::GI_BVH_MISSING_INSTANCES;
        static_assert(GI_BVH_MISSING_INSTANCES == GpuSoftwareRayTracer::BvhGpuAddresses::MISSING_INSTANCES);
        static constexpr uint32_t GI_BVH_MISSING_TLAS_NODES = Renderer::Graphics::GI_BVH_MISSING_TLAS_NODES;
        static_assert(GI_BVH_MISSING_TLAS_NODES == GpuSoftwareRayTracer::BvhGpuAddresses::MISSING_TLAS_NODES);
        static constexpr uint32_t GI_BVH_MISSING_MATERIALS = Renderer::Graphics::GI_BVH_MISSING_MATERIALS;
        static_assert(GI_BVH_MISSING_MATERIALS == GpuSoftwareRayTracer::BvhGpuAddresses::MISSING_MATERIALS);

#pragma endregion

        // Scene-level geometry ownership (meshes, cluster DAGs). Exposed for the
        // debug command layer; render passes receive it through the frame inputs.
        SceneSubmitter&       GetSceneSubmitter()       { return m_sceneSubmitter; }
        MeshBuffer&           GetMeshBuffer()           { return m_meshBuffer; }
        const SceneSubmitter& GetSceneSubmitter() const { return m_sceneSubmitter; }

        // Overwrites the uploaded vertex buffer of submitted mesh `meshIndex` (SceneSubmitter::GetMeshes()
        // order) in place, for a mesh whose topology stays fixed while its vertices animate. Fails when
        // the mesh has no RHI vertex buffer or `count` differs from its vertex count. On the DX12 frame path
        // static vertex buffers are GpuOnly, so it also fails unless the mesh was marked dynamicVertices
        // (StaticModel::SetDynamicVertices), which keeps its buffer CpuToGpu. Debt: that buffer is
        // written while earlier frames may still read it (no ring); the CPU copy in the
        // submitter, bounds, ray-tracing BLAS and cluster DAG keep the old vertices.
        bool UpdateStaticMeshVertices(size_t meshIndex, const Vertex* vertices, size_t count);
        // Writes vertices [firstVertex, firstVertex + count) of mesh `meshIndex` into the next copy of a vertex
        // buffer ring (MeshBuffer::WriteDynamicVertices, GetBackBufferCount() + 1 copies, created on the first
        // call), so no copy is rewritten while a frame in flight reads it. `vertices` is the whole array and
        // vertexCount must equal the uploaded count: the ranges the other copies missed are copied from it too.
        // Several calls between two Render() calls write the same copy. Do not mix with UpdateStaticMeshVertices
        // on the same mesh. The submitter's CPU copy, bounds, ray-tracing BLAS and cluster DAG keep the uploaded
        // vertices. The copy count assumes the DX12 frame coordinator (one fence per back buffer); the other
        // backends' frame latency was not checked.
        bool UpdateStaticMeshDynamicVertices(size_t meshIndex, const Vertex* vertices, size_t vertexCount,
                                             size_t firstVertex, size_t count, size_t* writtenVertices = nullptr);
        // Vertex-path draws of mesh `meshIndex` use only its first `indexCount` indices until the next upload
        // (MeshBuffer::SetDrawIndexCount). For fixed-capacity dynamic meshes, so unused slots cost nothing.
        bool SetStaticMeshDrawIndexCount(size_t meshIndex, size_t indexCount);
        // Mesh `meshIndex` is drawn from GPU-written geometry until ClearStaticMeshGpuGeometry or the next upload
        // (MeshBuffer::SetGpuGeometry). DX12 only in practice (DrawIndexedIndirect). Not for meshes that use
        // UpdateStaticMeshDynamicVertices. The submitter's bounds stay those of the uploaded vertices.
        bool SetStaticMeshGpuGeometry(size_t meshIndex, RhiBufferHandle vertexBuffer, RhiBufferHandle indirectArgs);
        void ClearStaticMeshGpuGeometry(size_t meshIndex);
        // GPU marching tetrahedra over the smoke density (TODO 3b-7). While enabled, the frame records it right
        // after SmokeVolumeSim::Update, so the mesh lags the smoke by one frame like SmokeVolumeRenderPass.
        // Created lazily on the first call; nullptr when the backend cannot run it (not DX12) or creation failed.
        Fluid::GpuIsoSurfaceExtractor* GetSmokeSurfaceExtractor(std::string* outError = nullptr);

        RenderEngine();
        ~RenderEngine();

        bool Initialize(HWND hWnd, UINT width, UINT height);

        // ---- Progressive boot (StartupCoordinator-driven) ----
        // Initialize() above remains the synchronous composite (core + frame infra +
        // finalize + all deferred tasks inline) for runtime backend switching and tools.
        //
        // Device, backbuffers, SRV heap, light system, scene submitter, the full raster
        // shader/PSO cache and builtin pass registration. Main thread (~1s warm). No
        // frame infrastructure yet -- rendering is not possible until the two calls below.
        bool InitializeCore(HWND hWnd, UINT width, UINT height);
        // RendererFrameCoordinator init (allocators/fences/command lists). Safe to call
        // from a JobSystem worker when GetBackendCapabilities().supportsThreadedResourceCreation;
        // this keeps the D3D12 debug-layer/GBV first-command-list stall off the message pump.
        bool InitializeFrameInfrastructure();
        // Main thread, after InitializeFrameInfrastructure: render target pool, default
        // material textures (deferred upload batch), compute command resources. Sets
        // coreReady/rasterReady on success.
        bool FinalizeCoreInitialization();
        void MarkRasterSubsystemsReady();
        // Registers every remaining init step (SWRT, GI probe grid, debug visualization,
        // fluid sim+pass, particles+pass, DXR) as scheduler tasks; each task publishes its
        // RendererReadyState flag and inserts its render pass on completion.
        void RegisterDeferredInitTasks(Common::Boot::InitTaskScheduler& scheduler);
        // Minimal presentable frame during boot: acquire, clear, optional overlay
        // (loading UI), present. Requires FinalizeCoreInitialization.
        void RenderBootFrame(const OverlayRenderCallback& overlay = {});
        const RendererReadyState& GetReadyState() const { return m_readyState; }
        RendererReadyState& GetReadyStateMutable() { return m_readyState; }

        void Render(const OverlayRenderCallback& overlay = {});
        void WaitForGPU();

        // --- Debug screenshot -------------------------------------------------------
        // Queues a capture of the next presented frame. The copy is recorded inside the
        // frame that is already being built, so the result only becomes available after
        // that frame has been submitted -- poll ConsumeScreenshotResult for it.
        void RequestScreenshot(const std::wstring& path);
        // name: "backbuffer" / "shadow0".."shadow3" / "gbuffer.albedo" / "gbuffer.normal" / "gbuffer.material" / "gbuffer.emissive" / "gbuffer.specular"
        // Return value is empty string on success, non-empty error message otherwise.
        std::string RequestTargetDump(const std::string& name, const std::wstring& path);
        bool HasPendingScreenshotRequest() const { return m_screenshotRequested; }
        // Returns true and fills `outMessage` once a queued capture has finished (either
        // way), clearing the result. Returns false while a capture is still in flight or
        // when nothing was ever requested.
        bool ConsumeScreenshotResult(std::string& outMessage);

        // --- GPU timing -------------------------------------------------------------
        // Per-pass GPU milliseconds for the most recent frame whose results have been read
        // back (kFrameLatency frames behind the frame currently being recorded). Empty
        // until enough frames have been presented, or if the profiler failed to initialize.
        const std::vector<GpuTimestampProfiler::ScopeResult>& GetGpuPassTimings() const
        {
            return m_gpuTimestampProfiler.GetResults();
        }
        // False means the profiler never initialized, so timings will never arrive; an empty
        // timing list while this is true just means the latency window has not filled yet.
        bool IsGpuTimingReady() const { return m_gpuTimestampProfiler.IsReady(); }
        // Detail scopes inside passes (Shadow.Clear/Reset/Select/Args/Draw/Tail_c<N>); kept out
        // of GetGpuPassTimings so pass totals are unchanged. Off by default.
        void SetGpuDetailTiming(bool enabled) { m_gpuTimestampProfiler.SetDetailEnabled(enabled); }
        bool GetGpuDetailTiming() const { return m_gpuTimestampProfiler.IsDetailEnabled(); }
        const std::vector<GpuTimestampProfiler::ScopeResult>& GetGpuDetailTimings() const
        {
            return m_gpuTimestampProfiler.GetDetailResults();
        }
        // Diagnostic counters; see GpuTimestampProfiler for what each distinguishes.
        uint32_t GetGpuTimingScopesThisFrame() const { return m_gpuTimestampProfiler.GetScopesThisFrame(); }
        uint32_t GetGpuTimingLastResolvedScopeCount() const { return m_gpuTimestampProfiler.GetLastResolvedScopeCount(); }
        uint64_t GetGpuTimingLastUpdateRequestedFrame() const { return m_gpuTimestampProfiler.GetLastUpdateRequestedFrame(); }
        uint64_t GetGpuTimingLastUpdateSlotFrame() const { return m_gpuTimestampProfiler.GetLastUpdateSlotFrame(); }
        bool     GetGpuTimingLastUpdateSlotValid() const { return m_gpuTimestampProfiler.GetLastUpdateSlotValid(); }
        uint64_t GetGpuTimingFrameCounter() const { return m_gpuProfilerFrameCounter; }

        void UpdateCameraCB(const RenderCameraProxy* camera);
        void SubmitRenderProxies(std::vector<RenderProxy>&& proxies);
        void SubmitSkinnedRenderProxies(std::vector<SkinnedRenderProxy>&& proxies);
        void ClearSubmittedRenderProxies();
        void ClearRenderObjects();
        void SetDeltaTime(float dt) { m_deltaTime = dt; }
        void SetSkyboxHdrEquirectData(std::vector<float> pixels, UINT width, UINT height);
        // Adopts worker-pregenerated IBL data (equirect pixels are set separately via
        // SetSkyboxHdrEquirectData). Sets skyboxIblReady. Main thread.
        void AdoptPregeneratedIbl(IblSystem::GeneratedIblData&& data);
        void SetSkyboxLdrEquirectData(std::vector<uint8_t> pixels, UINT width, UINT height);
        void SetSkyboxLdrCubemapFacesData(std::vector<std::vector<uint8_t>> facePixels, UINT width, UINT height);
        void SetSkyboxLoadFormat(SkyboxLoadFormat format);
        bool GetShowDirectionalLightOnSkybox() const { return m_skybox.IsDirectionalLightMarkerEnabled(); }
        void SetShowDirectionalLightOnSkybox(bool enabled) { m_skybox.SetDirectionalLightMarkerEnabled(enabled); }
        float GetDirectionalLightOnSkyboxAngularRadius() const { return m_skybox.GetDirectionalLightMarkerAngularRadius(); }
        void SetDirectionalLightOnSkyboxAngularRadius(float radians) { m_skybox.SetDirectionalLightMarkerAngularRadius(radians); }
        const Effects::SkyGradientSettings& GetSkyGradientSettings() const { return m_skybox.GetSkyGradient(); }
        void SetSkyGradientSettings(const Effects::SkyGradientSettings& settings) { m_skybox.SetSkyGradient(settings); }
        NodeHandle AddNode(const std::shared_ptr<IRenderNode>& renderNode);
        void SetRenderNodePreset(std::shared_ptr<IRenderNode> renderNode);
        void UseDefaultRenderNodePreset();
        void UseToonRenderNodePreset();
        PassHandle AddPass(const std::shared_ptr<IRenderPass>& renderPass);
        PassHandle AddPassBefore(std::string_view targetTag, const std::shared_ptr<IRenderPass>& renderPass);
        PassHandle AddPassAfter(std::string_view targetTag, const std::shared_ptr<IRenderPass>& renderPass);
        bool ReplacePass(std::string_view targetTag, const std::shared_ptr<IRenderPass>& renderPass);
        bool AddPhaseCompletionNode(std::string_view phaseTag,
                                    std::string_view nodeName,
                                    const PhaseCompletionCallback& execute,
                                    PhaseCompletionMode mode = PhaseCompletionMode::Deterministic,
                                    const RenderPassRequirements& requirements = {});
        void ClearPhaseCompletionNodes();
        void ClearPasses();
        const std::vector<RenderPassType>& GetRenderPassSequence() const { return m_passRegistry.GetRenderPassSequence(); }
        void SetRenderPassSequence(const std::vector<RenderPassType>& sequence);
        // Tags of every pass in the graph in execution order: the sequence passes and the ones
        // inserted by tag (Fxaa, VolumetricFog, ...), which GetRenderPassSequence does not list.
        std::vector<std::string> GetRenderPassTags() const;
        void RefreshEnvironmentAssets();
        // Stage TD-2: per-frame GPU sky atmosphere (Skybox::SetAtmosphereSky). Enabling or disabling waits for
        // the GPU (descriptors are rewritten); updating the settings while enabled does not. DX12 only.
        void SetAtmosphereSky(const AtmosphereSkySettings& settings);
        // Stage TD-3e: star catalogue for the per-pixel sky stars (BuildBrightStarGrid output); waits for the GPU.
        bool SetSkyStarCatalog(const std::vector<float>& packed);
        const AtmosphereSkySettings& GetAtmosphereSky() const { return m_skybox.GetAtmosphereSky(); }
        AtmosphereSkyStats GetAtmosphereSkyStats() const { return m_skybox.GetAtmosphereSkyStats(); }
        void SetGraphicsRuntime(GraphicsRuntime runtime) { m_graphicsRuntime = runtime; }
        GraphicsRuntime GetGraphicsRuntime() const { return m_graphicsRuntime; }
        void SetRHIBackend(RHIBackend backend) { SetGraphicsRuntime(backend); }
        RHIBackend GetRHIBackend() const { return GetGraphicsRuntime(); }
        void SetGraphicsBackend(GraphicsBackend backend) { SetRHIBackend(backend); }
        GraphicsBackend GetGraphicsBackend() const { return GetRHIBackend(); }

        // Whole-struct access for persistence (save/restore the full render config).
        // m_settings is a RenderFeatureSettings (adds clamping helpers, no extra data),
        // so assigning through the RenderSettings base copies all persisted fields.
        const RenderSettings& GetRenderSettings() const { return m_settings; }
        void SetRenderSettings(const RenderSettings& settings) { static_cast<RenderSettings&>(m_settings) = settings; }

        float GetIblIntensity() const { return m_settings.iblIntensity; }
        void SetIblIntensity(float intensity) { m_settings.SetIblIntensity(intensity); }
        // Resizes the render resolution (m_viewport and every size-dependent target) without
        // touching the swap chain. Waits for the GPU.
        // width / height are the output size; the scene targets get output x renderScale (see
        // RenderSettings::renderScale), the tone map and the passes after it draw at the output size.
        void ApplyRenderSize(UINT width, UINT height);
        void ResizeViewport(UINT width, UINT height);
        // Temporal upscaling inputs (RendererTemporalUpscale.cpp, Docs/Notes/temporal-upscaling-prereqs.md).
        float GetRenderScale() const { return m_settings.renderScale; }
        void SetRenderScale(float scale) { m_settings.renderScale = scale; }
        bool GetTemporalJitterEnabled() const { return m_settings.temporalJitter; }
        void SetTemporalJitterEnabled(bool enable) { m_settings.temporalJitter = enable; }
        bool GetMotionVectorsEnabled() const { return m_settings.motionVectors; }
        void SetMotionVectorsEnabled(bool enable) { m_settings.motionVectors = enable; }
        TemporalUpscalerKind GetTemporalUpscaler() const { return m_settings.temporalUpscaler; }
        void SetTemporalUpscaler(TemporalUpscalerKind kind) { m_settings.temporalUpscaler = kind; }
        // TemporalUpscaler's last status ("off", "ready fsr", "failed: ..."), for render.upscaler.
        std::string GetTemporalUpscalerStatus() const;
        // What the last recorded frame used, for render.upscale.
        struct TemporalUpscaleState
        {
            UINT renderWidth = 0;
            UINT renderHeight = 0;
            UINT outputWidth = 0;
            UINT outputHeight = 0;
            float jitterPixels[2] = {};
            uint32_t jitterPhaseCount = 0;
            float mipBias = 0.0f;
            bool motionVectorsActive = false;
            bool upscalerActive = false;
        };
        TemporalUpscaleState GetTemporalUpscaleState() const;
        // CPU check of the Halton table and the jitter / motion vector sign conventions on the current
        // camera ("OK selftest ..." / "ERR ..."); render.upscale selftest.
        std::string RunTemporalUpscaleSelfTest() const;
        // Bloom (BloomRenderer, run inside ToneMapSceneColor). Off by default -- see RenderSettings.h.
        bool GetBloomEnabled() const { return m_settings.bloomEnabled; }
        void SetBloomEnabled(bool enable) { m_settings.bloomEnabled = enable; }
        float GetBloomIntensity() const { return m_settings.bloomIntensity; }
        void SetBloomIntensity(float intensity) { m_settings.bloomIntensity = intensity; }
        float GetBloomRadius() const { return m_settings.bloomRadius; }
        void SetBloomRadius(float radius) { m_settings.bloomRadius = radius; }
        // God rays (LightShaftRenderPass). Off by default -- see RenderSettings.h.
        bool GetLightShaftEnabled() const { return m_settings.lightShaftEnabled; }
        void SetLightShaftEnabled(bool enable) { m_settings.lightShaftEnabled = enable; }
        float GetLightShaftIntensity() const { return m_settings.lightShaftIntensity; }
        void SetLightShaftIntensity(float intensity) { m_settings.lightShaftIntensity = intensity; }
        // W1 watercolor post-process (WatercolorRenderPass). Off by default -- see RenderSettings.h.
        const WatercolorSettings& GetWatercolorSettings() const { return m_settings.watercolor; }
        void SetWatercolorSettings(const WatercolorSettings& settings) { m_settings.watercolor = settings; }
        // ASC CDL grade in ToneMap_PS. Off by default -- see RenderSettings.h.
        const ColorGradingSettings& GetColorGradingSettings() const { return m_settings.colorGrading; }
        void SetColorGradingSettings(const ColorGradingSettings& settings) { m_settings.colorGrading = settings; }
        // Depth split view (DepthSplitRenderPass). Off by default -- see RenderSettings.h.
        bool GetDepthSplitEnabled() const { return m_settings.depthSplitEnabled; }
        void SetDepthSplitEnabled(bool enable) { m_settings.depthSplitEnabled = enable; }
        float GetDepthSplitPosition() const { return m_settings.depthSplitPosition; }
        void SetDepthSplitPosition(float position) { m_settings.depthSplitPosition = std::clamp(position, 0.0f, 1.0f); }
        float GetDepthSplitRange() const { return m_settings.depthSplitRange; }
        void SetDepthSplitRange(float range) { m_settings.depthSplitRange = range; }
        SplitViewMode GetDepthSplitView() const { return m_settings.depthSplitView; }
        void SetDepthSplitView(SplitViewMode view) { m_settings.depthSplitView = view; }

        // Lens flare (LensFlareRenderPass). Off by default -- see RenderSettings.h.
        bool GetLensFlareEnabled() const { return m_settings.lensFlareEnabled; }
        void SetLensFlareEnabled(bool enable) { m_settings.lensFlareEnabled = enable; }
        float GetLensFlareIntensity() const { return m_settings.lensFlareIntensity; }
        void SetLensFlareIntensity(float intensity) { m_settings.lensFlareIntensity = intensity; }
        int GetLensFlareBladeCount() const { return m_settings.lensFlareBladeCount; }
        // 0 = authored sprite table, 1 = Silicon Studio procedural, 2 = ray traced (not yet).
        int GetLensFlareMode() const { return m_settings.lensFlareMode; }
        void SetLensFlareMode(int mode) { m_settings.lensFlareMode = mode; }
        void SetLensFlareBladeCount(int blades) { m_settings.lensFlareBladeCount = blades; }
        const LensFlareRandomness& GetLensFlareRandomness() const { return m_settings.lensFlareRandomness; }
        void SetLensFlareRandomness(const LensFlareRandomness& randomness) { m_settings.lensFlareRandomness = randomness; }

        bool GetUseTessellation() const { return m_settings.useTessellation; }
        // Turning tessellation on or off means HS/DS (the UI's mode); render.tessellation 2 sets the AS/MS flag after this.
        void SetUseTessellation(bool enable) { m_settings.useTessellation = enable; m_settings.tessellationMeshShader = false; }
        bool GetTessellationMeshShader() const { return m_settings.tessellationMeshShader; }
        void SetTessellationMeshShader(bool enable) { m_settings.tessellationMeshShader = enable; }
        bool GetTessWireframeEnabled() const { return m_settings.tessWireframeEnabled; }
        void SetTessWireframeEnabled(bool enable) { m_settings.tessWireframeEnabled = enable; }
        bool GetTessDebugColorsEnabled() const { return m_settings.tessDebugColorsEnabled; }
        void SetTessDebugColorsEnabled(bool enable) { m_settings.tessDebugColorsEnabled = enable; }
        bool GetUseMeshShader()   const { return m_settings.useMeshShader; }
        void SetUseMeshShader(bool enable) { m_settings.useMeshShader = enable; }
        float GetClusterLodThresholdPx() const { return m_settings.clusterLodThresholdPx; }
        void SetClusterLodThresholdPx(float pixels) { m_settings.clusterLodThresholdPx = pixels; }
        // In shadow-map texels, not screen pixels: shadow views run the ortho LOD mode.
        float GetClusterShadowLodThresholdPx() const { return m_settings.clusterShadowLodThresholdPx; }
        void SetClusterShadowLodThresholdPx(float texels) { m_settings.clusterShadowLodThresholdPx = texels; }
        // cascade 0..3; texels < 0 = follow the shared threshold.
        float GetClusterShadowCascadeLodOverridePx(uint32_t cascade) const { return cascade < 4u ? m_settings.clusterShadowCascadeLodThresholdPx[cascade] : -1.0f; }
        void SetClusterShadowCascadeLodOverridePx(uint32_t cascade, float texels) { if (cascade < 4u) { m_settings.clusterShadowCascadeLodThresholdPx[cascade] = texels; } }
        float GetEffectiveClusterShadowLodThresholdPx(uint32_t cascade) const
        {
            const float overridePx = GetClusterShadowCascadeLodOverridePx(cascade);
            return overridePx >= 0.0f ? overridePx : m_settings.clusterShadowLodThresholdPx;
        }
        bool GetClusterShadowSelectOnly() const { return m_settings.clusterShadowSelectOnly; }
        void SetClusterShadowSelectOnly(bool selectOnly) { m_settings.clusterShadowSelectOnly = selectOnly; }
        bool GetClusterSelectStats() const { return m_settings.clusterSelectStats; }
        void SetClusterSelectStats(bool enabled) { m_settings.clusterSelectStats = enabled; }
        uint32_t GetClusterDebugMode() const { return m_settings.clusterDebugMode; }
        void SetClusterDebugMode(uint32_t mode) { m_settings.clusterDebugMode = mode; }
        bool GetProceduralMeshletEnabled() const { return m_settings.proceduralMeshletEnabled; }
        void SetProceduralMeshletEnabled(bool enable) { m_settings.proceduralMeshletEnabled = enable; }
        const ClusterDrawStats& GetLastClusterDrawStats() const { return m_lastClusterDrawStats; }
        const ClusterDrawStats& GetLastClusterShadowStats() const { return m_lastClusterShadowStats; }
        const ClusterStreamingFeedback& GetClusterStreamingFeedback() const { return m_clusterStreamingFeedback; }
        const ClusterResidencyManager& GetClusterResidency() const { return m_clusterResidency; }
        const ClusterPagePool& GetClusterPagePool() const { return m_clusterPagePool; }
        ClusterPagePool& GetClusterPagePool() { return m_clusterPagePool; }   // debug commands reset the peak-load record
        bool GetNativeShadowEnabled() const { return m_settings.nativeShadowEnabled; }
        void SetNativeShadowEnabled(bool enable) { m_settings.nativeShadowEnabled = enable; }
        bool GetClusterGpuCulling() const { return m_settings.clusterGpuCulling; }
        void SetClusterGpuCulling(bool enable) { m_settings.clusterGpuCulling = enable; }
        bool GetClusterGpuMainView() const { return m_settings.clusterGpuMainView; }
        void SetClusterGpuMainView(bool enable) { m_settings.clusterGpuMainView = enable; }
        uint32_t GetClusterRasterMode() const { return m_settings.clusterRasterMode; }
        void SetClusterRasterMode(uint32_t mode) { m_settings.clusterRasterMode = mode; }
        bool IsClusterVertexRasterValid() const { return m_clusterVertexRaster.IsValid(); }
        bool IsClusterVertexRasterWorkGraphValid() const { return m_clusterVertexRaster.IsWorkGraphValid(); }
        bool GetClusterOcclusion() const { return m_settings.clusterOcclusion; }
        void SetClusterOcclusion(bool enable) { m_settings.clusterOcclusion = enable; }
        // VG-a: occlusion counts of the main view's last completed recording (valid = it ran with occlusion).
        struct ClusterOcclusionStats
        {
            bool valid = false;
            uint32_t passOneVisible = 0;
            uint32_t candidates = 0;
            uint32_t drawnWhenFull = 0;
            uint32_t recovered = 0;
        };
        const ClusterOcclusionStats& GetClusterOcclusionStats() const { return m_clusterOcclusionStats; }
        bool GetClusterShadowOcclusion() const { return m_settings.clusterShadowOcclusion; }
        void SetClusterShadowOcclusion(bool enable) { m_settings.clusterShadowOcclusion = enable; }
        uint32_t GetClusterShadowHzbMaxSize() const { return m_settings.clusterShadowHzbMaxSize; }
        void SetClusterShadowHzbMaxSize(uint32_t size) { m_settings.clusterShadowHzbMaxSize = size; }
        // Per directional cascade, same counts as above (VG-a shadow, GPU-culled cascades only).
        const ClusterOcclusionStats& GetClusterShadowOcclusionStats(uint32_t cascade) const
        {
            return m_clusterShadowOcclusionStats[cascade < ClusterGpuCulling::kMainViewSlot ? cascade : 0u];
        }
        uint32_t GetClusterStreamRetentionFrames() const { return m_clusterResidency.GetStats().retentionFrames; }
        void SetClusterStreamRetentionFrames(uint32_t frames) { m_clusterResidency.SetRetentionFrames(frames); }
        uint32_t GetClusterStreamBudgetGroups() const { return m_settings.clusterStreamBudgetGroups; }
        void SetClusterStreamBudgetGroups(uint32_t budget)
        {
            m_settings.clusterStreamBudgetGroups = budget;
            m_clusterResidency.SetBudget(budget);
        }
        RenderPathMode GetRenderPathMode() const { return m_settings.renderPathMode; }
        void SetRenderPathMode(RenderPathMode mode);
        RayTracingPerformancePreset GetRayTracingPerformancePreset() const { return m_settings.rayTracingPerformancePreset; }
        void SetRayTracingPerformancePreset(RayTracingPerformancePreset preset) { m_settings.rayTracingPerformancePreset = preset; }
        bool GetRayTracingDynamicResolutionEnabled() const { return m_settings.rayTracingDynamicResolutionEnabled; }
        void SetRayTracingDynamicResolutionEnabled(bool enabled) { m_settings.rayTracingDynamicResolutionEnabled = enabled; }
        uint32_t GetRayTracingMaxBounceCount() const { return m_settings.rayTracingMaxBounceCount; }
        void SetRayTracingMaxBounceCount(uint32_t count) { m_settings.SetRayTracingMaxBounceCount(count); }
        bool GetRasterSoftwareRayTracedDirectionalShadowEnabled() const
        {
            return m_settings.rasterSoftwareRayTracedDirectionalShadowEnabled;
        }
        void SetRasterSoftwareRayTracedDirectionalShadowEnabled(bool enabled)
        {
            const RenderFeatureSettingChanges changes =
                m_settings.SetRasterSoftwareRayTracedDirectionalShadowEnabled(enabled);
            if (changes.invalidateShadowCache) {
                m_rayTracing.Executor().InvalidateShadowCache();
            }
        }
        // Cel shading controls, forwarded to LightSystem which owns the light constant buffer.
        void SetDirectionalBrdfApprox(uint32_t bits) { m_lightSystem.SetDirectionalBrdfApprox(bits); }
        uint32_t GetDirectionalBrdfApprox() const { return m_lightSystem.GetDirectionalBrdfApprox(); }
        // Debug-only (`render.diffuse`, not saved, DX12 PBR): Burley instead of Lambert diffuse.
        void SetDiffuseBurley(bool enabled) { m_lightSystem.SetDiffuseBurley(enabled); }
        bool IsDiffuseBurley() const { return m_lightSystem.IsDiffuseBurley(); }
        // Debug-only (`render.transmission`, not saved, DX12 forward): rough refractive or the older transmission.
        void SetRoughTransmission(bool enabled) { m_lightSystem.SetRoughTransmission(enabled); }
        bool IsRoughTransmission() const { return m_lightSystem.IsRoughTransmission(); }
        LightSystem::ToonSettings GetToonSettings() const { return m_lightSystem.GetToonSettings(); }
        void SetToonSettings(const LightSystem::ToonSettings& settings) { m_lightSystem.SetToonSettings(settings); }
        LightSystem::StylizedPbrSettings GetStylizedPbrSettings() const { return m_lightSystem.GetStylizedPbrSettings(); }
        void SetStylizedPbrSettings(const LightSystem::StylizedPbrSettings& settings) { m_lightSystem.SetStylizedPbrSettings(settings); }
        const LightSystem::ToonFaceSettings& GetToonFaceSettings() const { return m_lightSystem.GetToonFaceSettings(); }
        void SetToonFaceSettings(const LightSystem::ToonFaceSettings& settings) { m_lightSystem.SetToonFaceSettings(settings); }
        const LightSystem::ToonHairSettings& GetToonHairSettings() const { return m_lightSystem.GetToonHairSettings(); }
        void SetToonHairSettings(const LightSystem::ToonHairSettings& settings) { m_lightSystem.SetToonHairSettings(settings); }
        const LightSystem::ToonEdgeSettings& GetToonEdgeSettings() const { return m_lightSystem.GetToonEdgeSettings(); }
        const LightSystem::ToonOutlineScaleSettings& GetToonOutlineScaleSettings() const { return m_lightSystem.GetToonOutlineScaleSettings(); }
        void SetToonOutlineScaleSettings(const LightSystem::ToonOutlineScaleSettings& settings) { m_lightSystem.SetToonOutlineScaleSettings(settings); }
        void SetToonEdgeSettings(const LightSystem::ToonEdgeSettings& settings) { m_lightSystem.SetToonEdgeSettings(settings); }
        bool IsToonEdgeInGraph() const { return HasRenderPass("ToonEdge"); }
        const LightSystem::ToonHairShadowSettings& GetToonHairShadowSettings() const { return m_lightSystem.GetToonHairShadowSettings(); }
        void SetToonHairShadowSettings(const LightSystem::ToonHairShadowSettings& settings) { m_lightSystem.SetToonHairShadowSettings(settings); }
        const LightSystem::ToonHeadNormalSettings& GetToonHeadNormalSettings() const { return m_lightSystem.GetToonHeadNormalSettings(); }
        void SetToonHeadNormalSettings(const LightSystem::ToonHeadNormalSettings& settings) { m_lightSystem.SetToonHeadNormalSettings(settings); }
        // Uploads the SDF face-shadow threshold map (R = threshold, UNORM linear) bound at t19 by
        // the GBuffer pass (RendererToonFace.cpp). One map for the whole scene. A replaced map's
        // texture is kept alive in m_defaultTextures (a small leak per call, debug-only use).
        bool SetToonFaceShadowMap(const CpuTextureRgba8& map);
        bool HasToonFaceShadowMap() const { return m_toonFaceShadowMap != nullptr; }

        // GI / SSR / SWRT / HWRT are mutually exclusive (RendererEnums::IndirectLightingMethod).
        // The individual switches keep working and enforce it too: turning GI on clears both
        // raster reflections, turning a reflection on turns GI off. The DXR path wins the
        // readback because it ignores the probe flag and the raster reflection flags anyway.
        RendererEnums::IndirectLightingMethod GetIndirectLightingMethod() const
        {
            using Method = RendererEnums::IndirectLightingMethod;
            if (m_settings.renderPathMode == RenderPathMode::HardwareRayTracing) {
                return Method::HardwareRayTracing;
            }
            if (m_settings.rasterSoftwareRayTracedReflectionEnabled) {
                return Method::SoftwareRayTracedReflection;
            }
            if (m_settings.rasterScreenSpaceReflectionEnabled) {
                return Method::ScreenSpaceReflection;
            }
            return m_gi.ProbeGrid().GetEnabled() ? Method::ProbeGI : Method::None;
        }

        // Returns false (and changes nothing) for HardwareRayTracing when DXR is not supported.
        bool SetIndirectLightingMethod(RendererEnums::IndirectLightingMethod method)
        {
            using Method = RendererEnums::IndirectLightingMethod;
            if (method == Method::HardwareRayTracing && !IsHardwareRayTracingSupported()) {
                return false;
            }
            // Clear first, then enable, so no two are on even for an instant.
            SetRasterSoftwareRayTracedReflectionEnabled(false);
            SetRasterScreenSpaceReflectionEnabled(false);
            m_gi.ProbeGrid().SetEnabled(false);
            const RenderPathMode path = (method == Method::HardwareRayTracing)
                ? RenderPathMode::HardwareRayTracing : RenderPathMode::Raster;
            if (m_settings.renderPathMode != path) {
                SetRenderPathMode(path);
            }
            switch (method) {
                case Method::ProbeGI:                     SetGIEnabled(true); break;
                case Method::ScreenSpaceReflection:       SetRasterScreenSpaceReflectionEnabled(true); break;
                case Method::SoftwareRayTracedReflection: SetRasterSoftwareRayTracedReflectionEnabled(true); break;
                default: break;
            }
            return true;
        }

        bool GetRasterSoftwareRayTracedReflectionEnabled() const
        {
            return m_settings.rasterSoftwareRayTracedReflectionEnabled;
        }
        void SetRasterSoftwareRayTracedReflectionEnabled(bool enabled)
        {
            if (enabled) {
                m_gi.ProbeGrid().SetEnabled(false);
            }
            const RenderFeatureSettingChanges changes =
                m_settings.SetRasterSoftwareRayTracedReflectionEnabled(enabled);
            if (changes.invalidateSceneColorHistory) {
                m_sceneColorHistoryValid = false;
            }
            if (changes.reallocateReflectionResources) {
                m_rayTracing.Executor().OnReflectionTextureReallocated();
            }
        }
        bool GetRasterScreenSpaceReflectionEnabled() const
        {
            return m_settings.rasterScreenSpaceReflectionEnabled;
        }
        void SetRasterScreenSpaceReflectionEnabled(bool enabled)
        {
            if (enabled) {
                m_gi.ProbeGrid().SetEnabled(false);
            }
            const RenderFeatureSettingChanges changes =
                m_settings.SetRasterScreenSpaceReflectionEnabled(enabled);
            if (changes.reallocateReflectionResources) {
                m_rayTracing.Executor().OnReflectionResourcesReallocated();
            }
            if (changes.invalidateSceneColorHistory) {
                m_sceneColorHistoryValid = false;
            }
        }
        float GetSSRMaxDistance() const { return m_settings.ssrMaxDistance; }
        void SetSSRMaxDistance(float v) { m_settings.ssrMaxDistance = v; }
        float GetSSRThickness() const { return m_settings.ssrThickness; }
        void SetSSRThickness(float v) { m_settings.ssrThickness = v; }
        float GetSSRStepCount() const { return m_settings.ssrStepCount; }
        void SetSSRStepCount(float v) { m_settings.ssrStepCount = v; }
        float GetSSRRoughnessCutoff() const { return m_settings.ssrRoughnessCutoff; }
        void SetSSRRoughnessCutoff(float v) { m_settings.ssrRoughnessCutoff = v; }
        float GetSSRRefineSteps() const { return m_settings.ssrRefineSteps; }
        void SetSSRRefineSteps(float v) { m_settings.ssrRefineSteps = v; }
        float GetSSREdgeFade() const { return m_settings.ssrEdgeFade; }
        void SetSSREdgeFade(float v) { m_settings.ssrEdgeFade = v; }
        float GetSSRNormalOffset() const { return m_settings.ssrNormalOffset; }
        void SetSSRNormalOffset(float v) { m_settings.ssrNormalOffset = v; }
        float GetSSRIntensity() const { return m_settings.ssrIntensity; }
        void SetSSRIntensity(float v) { m_settings.ssrIntensity = v; }
        float GetSSRRoughnessBlur() const { return m_settings.ssrRoughnessBlur; }
        void SetSSRRoughnessBlur(float v) { m_settings.ssrRoughnessBlur = v; }
        float GetExposure() const { return m_settings.exposure; }
        void SetExposure(float v) { m_settings.exposure = v; }
        // Auto exposure (AutoExposure, DX12 raster tone map path). Turning it on restarts the
        // adaptation, so the first meter read jumps straight to its target.
        bool GetAutoExposureEnabled() const { return m_settings.autoExposure; }
        void SetAutoExposureEnabled(bool enabled)
        {
            if (enabled && !m_settings.autoExposure) {
                m_autoExposure.Reset();
            }
            m_settings.autoExposure = enabled;
        }
        const AutoExposureSettings& GetAutoExposureSettings() const { return m_settings.autoExposureSettings; }
        void SetAutoExposureSettings(const AutoExposureSettings& s) { m_settings.autoExposureSettings = s; }
        const AutoExposure& GetAutoExposure() const { return m_autoExposure; }
        // Exposure the tone map uses this frame: the adapted one while auto is on and metered.
        float GetEffectiveExposure() const
        {
            return (m_settings.autoExposure && m_autoExposure.HasExposure()) ? m_autoExposure.GetExposure()
                                                                             : m_settings.exposure;
        }
        // HDR10 output toggle (DX12 raster path only). The swap chain format / colour space only
        // actually change on the next ResizeViewport call (see Renderer.cpp), not the instant this
        // is set -- see the comment there for why.
        bool GetEnableHdrOutput() const { return m_settings.enableHdrOutput; }
        void SetEnableHdrOutput(bool enable) { m_settings.enableHdrOutput = enable; }
        float GetHdrPaperWhiteNits() const { return m_settings.hdrPaperWhiteNits; }
        void SetHdrPaperWhiteNits(float nits) { m_settings.hdrPaperWhiteNits = nits; }
        bool GetRasterSoftwareRayTracedAmbientOcclusionEnabled() const
        {
            return m_settings.IsRasterSoftwareRayTracedAmbientOcclusionEnabled();
        }
        void SetRasterSoftwareRayTracedAmbientOcclusionEnabled(bool enabled)
        {
            m_settings.SetRasterSoftwareRayTracedAmbientOcclusionEnabled(enabled);
        }
        RendererEnums::AmbientOcclusionMode GetAmbientOcclusionMode() const
        {
            return m_settings.ambientOcclusionMode;
        }
        void SetAmbientOcclusionMode(RendererEnums::AmbientOcclusionMode mode)
        {
            m_settings.SetAmbientOcclusionMode(mode);
        }
        RuntimeAmbientOcclusionMethod GetRuntimeAmbientOcclusionMethod() const { return m_settings.runtimeAoMethod; }
        void SetRuntimeAmbientOcclusionMethod(RuntimeAmbientOcclusionMethod method)
        {
            // SSAO and GTAO share the SSAO temporal history; do not blend one method's AO into the other.
            if (method != m_settings.runtimeAoMethod) {
                m_ssaoTemporalHistoryValid = false;
            }
            m_settings.SetRuntimeAmbientOcclusionMethod(method);
        }
        bool GetRasterSoftwareRayTracedReSTIRLightingEnabled() const
        {
            return m_settings.rasterSoftwareRayTracedReSTIRLightingEnabled;
        }
        void SetRasterSoftwareRayTracedReSTIRLightingEnabled(bool enabled)
        {
            m_settings.rasterSoftwareRayTracedReSTIRLightingEnabled = enabled;
        }
        // True while DeferredLighting shades point / spot lights from the ReSTIR texture this frame.
        bool IsSwrtReSTIRLightingActive() const { return m_swrtReSTIRLightingReadable; }
        bool GetRasterSoftwareRayTracedReSTIRGIEnabled() const { return m_settings.rasterSoftwareRayTracedReSTIRGIEnabled; }
        void SetRasterSoftwareRayTracedReSTIRGIEnabled(bool enabled) { m_settings.rasterSoftwareRayTracedReSTIRGIEnabled = enabled; }
        bool GetReSTIRGITemporal() const { return m_settings.restirGITemporal; }
        void SetReSTIRGITemporal(bool enabled) { m_settings.restirGITemporal = enabled; }
        uint32_t GetReSTIRGISpatialSamples() const { return m_settings.restirGISpatialSamples; }
        void SetReSTIRGISpatialSamples(uint32_t count) { m_settings.restirGISpatialSamples = count; }
        // True while DeferredLighting takes its indirect diffuse from the ReSTIR GI texture this frame.
        bool IsSwrtReSTIRGIActive() const { return m_swrtReSTIRGIReadable; }
        bool GetSwrtUseReSTIR() const { return m_settings.swrtUseReSTIR; }
        void SetSwrtUseReSTIR(bool useReSTIR)
        {
            m_settings.swrtUseReSTIR = useReSTIR;
            ApplySwrtModeSetting();
        }
        void SetSwrtNrdEnabled(bool enabled) { m_rayTracing.SoftwareTracer().SetNrdEnabled(enabled); }
        const GpuSoftwareRayTracer& GetSoftwareRayTracer() const { return m_rayTracing.SoftwareTracer(); }
        uint32_t GetSwrtSamplingMode() const { return m_settings.swrtSamplingMode; }
        void SetSwrtSamplingMode(uint32_t mode) { m_settings.SetSwrtSamplingMode(mode); }
        uint32_t GetSwrtSamplesPerPixel() const { return m_settings.swrtSamplesPerPixel; }
        void SetSwrtSamplesPerPixel(uint32_t n) { m_settings.swrtSamplesPerPixel = n; }
        uint32_t GetSwrtMaxBounces() const { return m_settings.swrtMaxBounces; }
        void SetSwrtMaxBounces(uint32_t n) { m_settings.SetSwrtMaxBounces(n); }
        bool GetSwrtDenoiserEnabled() const { return m_settings.swrtDenoiserEnabled; }
        void SetSwrtDenoiserEnabled(bool enabled) { m_settings.swrtDenoiserEnabled = enabled; }
        // ReSTIR reflection colour history: on/off, current-frame weight when still / moving.
        bool  GetSwrtReflectionReSTIRTemporal() const { return m_settings.swrtReflectionReSTIRTemporal; }
        void  SetSwrtReflectionReSTIRTemporal(bool enabled) { m_settings.swrtReflectionReSTIRTemporal = enabled; }
        float GetSwrtReflectionTemporalAlpha() const { return m_settings.swrtReflectionTemporalAlpha; }
        void  SetSwrtReflectionTemporalAlpha(float a) { m_settings.swrtReflectionTemporalAlpha = a; }
        float GetSwrtReflectionMotionAlpha() const { return m_settings.swrtReflectionMotionAlpha; }
        void  SetSwrtReflectionMotionAlpha(float a) { m_settings.swrtReflectionMotionAlpha = a; }
        uint32_t GetSwrtReflectionAtrousIterations() const { return m_settings.swrtReflectionAtrousIterations; }
        void SetSwrtReflectionAtrousIterations(uint32_t n) { m_settings.SetSwrtReflectionAtrousIterations(n); }
        bool GetGIEnabled()     const { return m_gi.ProbeGrid().GetEnabled(); }
        // GI on turns both raster reflections off (see SetIndirectLightingMethod).
        void SetGIEnabled(bool e)
        {
            if (e) {
                SetRasterSoftwareRayTracedReflectionEnabled(false);
                SetRasterScreenSpaceReflectionEnabled(false);
            }
            m_gi.ProbeGrid().SetEnabled(e);
        }
        float GetGIIntensity()  const { return m_gi.ProbeGrid().GetGiIntensity(); }
        void SetGIIntensity(float v)  { m_gi.ProbeGrid().SetGiIntensity(v); }
        float GetGIBackfaceThreshold() const { return m_gi.ProbeGrid().GetBackfaceThreshold(); }
        void  SetGIBackfaceThreshold(float t) { m_gi.ProbeGrid().SetBackfaceThreshold(t); }
        float GetGINormalBias() const { return m_gi.ProbeGrid().GetNormalBias(); }
        void  SetGINormalBias(float b) { m_gi.ProbeGrid().SetNormalBias(b); }
        float GetGIEmaAlpha()   const { return m_gi.ProbeGrid().GetEmaAlpha(); }
        void SetGIEmaAlpha(float a)   { m_gi.ProbeGrid().SetEmaAlpha(a); }
        IrradianceProbeGrid& GetProbeGrid() { return m_gi.ProbeGrid(); }

        // GI bake control (works in all render modes including Raster)
        // (GlobalIlluminationSystem; the comments on the setters are there).
        void  RequestGIBake() { m_gi.RequestBake(); }
        void  ResetAndRebakeGI() { m_gi.ResetAndRebake(); }
        void  CancelGIBake() { m_gi.CancelBake(); }
        bool  IsGIBaking()        const { return m_gi.IsBakeRequested(); }
        bool  IsGIBaked()         const { return m_gi.ProbeGrid().IsBaked(); }
        bool  HasGIProbeData()    const { return m_gi.ProbeGrid().HasEverBaked(); }
        float GetGIBakeProgress() const { return GetGIBakeStatus().progress; }
        GIBakeStatus GetGIBakeStatus() const { return m_gi.GetBakeStatus(); }
        void  SetGIContinuousMode(bool enabled) { m_gi.SetContinuousMode(enabled); }
        bool  GetGIContinuousMode() const { return m_gi.GetContinuousMode(); }
        void     SetGIBounce(uint32_t passes, float gain) { m_gi.SetBounce(passes, gain); }
        uint32_t GetGIBouncePasses() const { return m_gi.GetBouncePasses(); }
        float    GetGIBounceGain()   const { return m_gi.GetBounceGain(); }
        uint32_t GetGIBakePass()     const { return m_gi.GetBakePass(); }
        void     SetGIRelocationPasses(uint32_t passes) { m_gi.SetRelocationPasses(passes); }
        uint32_t GetGIRelocationPasses() const { return m_gi.GetRelocationPasses(); }
        void     SetGIBackfaceMode(uint32_t mode) { m_gi.SetBackfaceMode(mode); }
        uint32_t GetGIBackfaceMode() const { return m_gi.GetBackfaceMode(); }
        bool  SaveGIProbeCache(const std::string& path, uint64_t stateHash);
        bool  LoadGIProbeCache(const std::string& path, uint64_t stateHash);

        // Fits the probe grid to the given world AABB and reallocates the buffer.
        // Safe to call after Initialize()  Euse before first rendered frame.
        void FitProbeGridToScene(float bMinX, float bMinY, float bMinZ,
                                  float bMaxX, float bMaxY, float bMaxZ,
                                  float margin = 1.0f);

        // World AABB over every ray-tracing scene instance. Returns false (outputs
        // untouched) while the scene has no instances yet.
        bool GetSceneWorldBounds(float outMin[3], float outMax[3]) const { return m_gi.GetSceneWorldBounds(outMin, outMax); }

        // Fits the probe grid to the whole loaded scene, coarsening the probe spacing as
        // needed to stay within probeBudget. Returns false and leaves the grid unchanged
        // when the scene bounds are not available yet.
        bool FitProbeGridToSceneAuto(float margin = 2.0f, std::uint32_t probeBudget = 16384u);

        // Sets the probe spacing and rebuilds the grid, then queues a rebake.
        // FitToSceneBoundsWithBudget only ever coarsens, so raising probeBudget alone can
        // never make the grid finer -- the base spacing has to be set first, which is what
        // this does. probeBudget therefore acts purely as a memory cap here.
        // Returns the spacing actually in use, which is coarser than requested when the
        // budget clamped it. Probe count scales with 1/spacing^3: halving the spacing is
        // eight times the probes, and eight times the bake.
        float SetProbeGridSpacing(float targetSpacing, std::uint32_t probeBudget = 16384u);
        // Same, but fits the grid to an explicit world box instead of every instance (PBRApp.scene also
        // holds Bistro at x=60, so the automatic box is ~195 m wide and a fine Sponza grid hits the budget).
        float SetProbeGridSpacingInBox(float targetSpacing, const float boxMin[3], const float boxMax[3],
                                       float margin, std::uint32_t probeBudget = 16384u);
        // Sparse GI probes (store only grid points near RT geometry); setting it rebuilds the layout and rebakes.
        void SetGISparseProbes(bool enabled);
        bool GetGISparseProbes() const { return m_gi.GetSparseProbes(); }
        // Volumetric cloud
        bool  GetVolumetricCloudEnabled()  const { return m_settings.volumetricCloudEnabled; }
        void  SetVolumetricCloudEnabled(bool e);
        float GetCloudCover()   const { return m_settings.cloudCover; }
        void  SetCloudCover(float v);
        float GetCloudDensity() const { return m_settings.cloudDensity; }
        void  SetCloudDensity(float v);
        float GetCloudWindSpeed() const { return m_settings.cloudWindSpeed; }
        void  SetCloudWindSpeed(float v);
        float GetCloudBaseAlt() const { return m_settings.cloudBaseAlt; }
        void  SetCloudBaseAlt(float v);
        float GetCloudTopAlt()  const { return m_settings.cloudTopAlt; }
        void  SetCloudTopAlt(float v);
        // CL-1 noise-texture clouds: mode, tile scales and bake state live on the pass.
        VolumetricCloudRenderPass* GetVolumetricCloudRenderPass() const { return m_passes.volumetricCloudRenderPass.get(); }
        // VF-1a ray-marched height fog (VolumetricFogRenderPass; settings defined in its header).
        VolumetricFogSettings GetVolumetricFogSettings() const;
        void SetVolumetricFogSettings(const VolumetricFogSettings& settings);
        // AP-1 aerial perspective of the GPU sky atmosphere (AerialPerspectiveRenderPass; settings in its header).
        // Has an effect only while SetAtmosphereSky is enabled. IsAerialPerspectiveActive = drawn this frame.
        AerialPerspectiveSettings GetAerialPerspectiveSettings() const;
        void SetAerialPerspectiveSettings(const AerialPerspectiveSettings& settings);
        bool IsAerialPerspectiveActive() const;
        // RP-1/RP-2 reflection probes (ReflectionProbeSystem; the capture sequence is described there).
        // The queue is serviced at the start of Render, so main thread between frames is fine.
        ReflectionProbeSystem& GetReflectionProbes() { return m_reflectionProbes; }
        const ReflectionProbeSystem& GetReflectionProbes() const { return m_reflectionProbes; }
        // True while a capture needs the view output at a fixed size (the face size); ViewportPresenter
        // requests that size instead of the dock's.
        bool GetViewOutputSizeOverride(UINT& width, UINT& height) const;

        DebugVisualizationSystem& GetDebugVisualization() { return m_debugVisualization; }
        const DebugVisualizationSystem& GetDebugVisualization() const { return m_debugVisualization; }
        // Re-inserts the debug probe grid node into the current pass list.
        // Call after ClearRenderPasses()+AddRenderPass() sequences (e.g. RayMarchApp).
        void ReinsertDebugProbeGrid();

        // Fluid surface (GPU heightfield water simulation).
        bool  GetFluidSurfaceEnabled()   const;
        void  SetFluidSurfaceEnabled(bool e);
        void  SetFluidGridOrigin(float x, float z)                 { m_fluidSim.SetGridOrigin(x, z); }
        void  SetFluidCellSize(float cellSize)                     { m_fluidSim.SetCellSize(cellSize); }
        void  SetFluidGridCount(uint32_t countX, uint32_t countZ)  { m_fluidSim.SetGridCount(countX, countZ); }
        void  FitFluidToSceneBounds(float minX, float minZ, float maxX, float maxZ, float margin = 1.0f)
        {
            m_fluidSim.FitToSceneBounds(minX, minZ, maxX, maxZ, margin);
        }
        float GetFluidSurfaceHeight() const { return m_fluidSim.GetSurfaceHeight(); }
        void  SetFluidSurfaceHeight(float y) { m_fluidSim.SetSurfaceHeight(y); }
        // --- Forward ocean surface (CPU-animated mesh, OceanSurfaceRenderPass; CinemaApp) ---
        // SetOceanSurfaceMesh waits for the GPU, replaces the mesh and inserts the pass after "FluidSurface".
        // UpdateOceanSurfaceVertices writes every vertex into the next ring copy (same count as the mesh).
        bool SetOceanSurfaceMesh(const Vertex* vertices, size_t vertexCount, const uint32_t* indices, size_t indexCount);
        bool UpdateOceanSurfaceVertices(const Vertex* vertices, size_t vertexCount);
        void ClearOceanSurfaceMesh();
        bool HasOceanSurfaceMesh() const { return m_passes.oceanSurfaceRenderPass && m_passes.oceanSurfaceRenderPass->HasMesh(); }
        bool IsOceanSurfaceInGraph() const { return HasRenderPass("OceanSurface"); }
        // --- Whitewater grain sprites (FoamSpriteRenderPass; CinemaApp) ---
        // SetFoamSpriteCapacity waits for the GPU, (re)creates buffers and inserts the pass after the ocean.
        // UpdateFoamSprites takes capacity * 4 vertices and draws the first liveGrains quads.
        bool SetFoamSpriteCapacity(uint32_t grainCapacity);
        bool UpdateFoamSprites(const Vertex* vertices, size_t vertexCount, uint32_t liveGrains);
        void ClearFoamSprites();
        bool IsFoamSpritesInGraph() const { return HasRenderPass("FoamSprites"); }
        // --- Firework star sprites (FireworkSpriteRenderPass, fed from FireworkSystem) ---
        // SetFireworkSpriteCapacity waits for the GPU, (re)creates buffers and inserts the pass.
        // UpdateFireworkSprites takes capacity * 4 vertices and draws the first liveStars quads.
        bool SetFireworkSpriteCapacity(uint32_t starCapacity);
        uint32_t GetFireworkSpriteCapacity() const;
        bool UpdateFireworkSprites(const Vertex* vertices, size_t vertexCount, uint32_t liveStars);
        // --- 3D Gaussian splats (GaussianSplatRenderPass, data from LoadGaussianSplatPly) ---
        // SetGaussianSplats waits for the GPU, uploads the cloud (replacing the previous one) and inserts the pass;
        // DX12 only. The back-to-front order is re-sorted on the CPU each frame the camera moved.
        bool SetGaussianSplats(const GaussianSplatData& data, std::string& error);
        void ClearGaussianSplats();
        // count 0 when nothing is loaded.
        void GetGaussianSplatStats(uint32_t& count, uint32_t& shDegree, double& uploadMs, double& lastSortMs,
                                   uint64_t& sorts) const;
        bool IsGaussianSplatsInGraph() const { return HasRenderPass("GaussianSplats"); }
        // Akinci 2013 thickness composite for foam grains (FoamThicknessRenderPass + FoamSprite_PS). Off by default.
        void SetFoamThicknessComposite(const FoamThicknessSettings& settings);
        FoamThicknessSettings GetFoamThicknessComposite() const;
        bool IsFoamThicknessCompositeEnabled() const;
        OceanSurfaceShading GetOceanSurfaceShading() const { return m_passes.oceanSurfaceRenderPass ? m_passes.oceanSurfaceRenderPass->GetShading() : OceanSurfaceShading{}; }
        void SetOceanSurfaceShading(const OceanSurfaceShading& shading) { EnsureOceanSurfacePass(); if (m_passes.oceanSurfaceRenderPass) m_passes.oceanSurfaceRenderPass->SetShading(shading); }
        // Ripple slope field for per-pixel ocean normals (OceanRippleParams). UpdateOceanSurfaceRipples copies
        // resolution^2 float2 slopes (power-of-two resolution) into the pass's ring; params only take effect while
        // a field has been uploaded. ClearOceanSurfaceMesh also releases the field.
        bool UpdateOceanSurfaceRipples(const float* slopes, uint32_t resolution);
        OceanRippleParams GetOceanSurfaceRippleParams() const { return m_passes.oceanSurfaceRenderPass ? m_passes.oceanSurfaceRenderPass->GetRippleParams() : OceanRippleParams{}; }
        void SetOceanSurfaceRippleParams(const OceanRippleParams& params) { EnsureOceanSurfacePass(); if (m_passes.oceanSurfaceRenderPass) m_passes.oceanSurfaceRenderPass->SetRippleParams(params); }
        // Water surface heights for the caustics on underwater receivers (OceanSurfaceHeightField, stage 4e-2):
        // side^2 floats, row-major in z, point (xi, zi) at (originX + xi * cellSize, originZ + zi * cellSize).
        // ClearOceanSurfaceMesh also releases them.
        bool UpdateOceanSurfaceHeights(const float* heights, uint32_t side, float originX, float originZ, float cellSize);
        // Underwater fog (UnderwaterRenderPass, stage 4g-1): drawn while the camera is below those heights.
        bool SetUnderwaterSettings(const UnderwaterSettings& settings);
        UnderwaterSettings GetUnderwaterSettings() const;
        bool IsUnderwaterInGraph() const { return HasRenderPass("Underwater"); }
        // --- Ray-marched particle volume (wind fire/smoke splatted on the CPU or GPU, ParticleVolumeRenderPass) ---
        bool GetParticleVolumeEnabled() const { return m_passes.particleVolumeRenderPass ? m_passes.particleVolumeRenderPass->IsEnabled() : false; }
        void SetParticleVolumeEnabled(bool e)
        {
            if (m_passes.particleVolumeRenderPass) {
                m_passes.particleVolumeRenderPass->SetEnabled(e);
                if (e) EnsureParticleVolumePassInserted();
            }
        }
        // cells: dims[0]*dims[1]*dims[2] float4 (smoke density, soot, flame density, flame age), x fastest.
        bool SetParticleVolumeData(const float origin[3], float cellSize, const uint32_t dims[3], const float* cells,
                                   uint64_t version)
        {
            return m_passes.particleVolumeRenderPass ? m_passes.particleVolumeRenderPass->SetVolumeData(origin, cellSize, dims, cells, version)
                                              : false;
        }
        // GPU splat: particles instead of cells (ParticleVolumeRenderPass::SetVolumeParticles).
        bool SetParticleVolumeParticles(const Fluid::SplatGridDesc& desc, const Fluid::ParticleVolumeParticle* particles,
                                        uint32_t count, float smokeDensityCap, uint64_t version)
        {
            return m_passes.particleVolumeRenderPass
                ? m_passes.particleVolumeRenderPass->SetVolumeParticles(desc, particles, count, smokeDensityCap, version)
                : false;
        }
        // Waits for the GPU and compares the last GPU-splatted cells with `cpuCells` (debug check).
        bool CompareParticleVolumeGpuCells(const float* cpuCells, uint64_t cellCount, float outMaxError[4])
        {
            return m_passes.particleVolumeRenderPass ? m_passes.particleVolumeRenderPass->CompareGpuCells(cpuCells, cellCount, outMaxError)
                                              : false;
        }
        void SetParticleVolumeStyle(const ParticleVolumeStyle& style)
        {
            if (m_passes.particleVolumeRenderPass) m_passes.particleVolumeRenderPass->SetStyle(style);
        }
        ParticleVolumeStyle GetParticleVolumeStyle() const
        {
            return m_passes.particleVolumeRenderPass ? m_passes.particleVolumeRenderPass->Style() : ParticleVolumeStyle{};
        }

        // --- Volumetric smoke (SmokeVolumeSim + SmokeVolumeRenderPass) ---
        // Off by default: the solver dispatches several compute passes per frame over the whole
        // grid whether or not anything is visible, so it is opt-in like the water surface.
        bool  GetSmokeEnabled() const;
        void  SetSmokeEnabled(bool e);
        void  SetSmokeEmitter(float x, float y, float z, float radius) { m_smokeSim.SetEmitter(x, y, z, radius); }
        void  SetSmokeEmitterActive(bool active) { m_smokeSim.SetEmitterActive(active); }
        bool  GetSmokeEmitterActive() const { return m_smokeSim.IsEmitterActive(); }
        void  SetSmokeBuoyancy(float b) { m_smokeSim.SetBuoyancy(b); }
        void  SetSmokeBuoyancyMode(SmokeVolumeSim::BuoyancyMode m) { m_smokeSim.SetBuoyancyMode(m); }
        SmokeVolumeSim::BuoyancyMode GetSmokeBuoyancyMode() const { return m_smokeSim.GetBuoyancyMode(); }
        void  SetSmokeTemperatureParams(float beta, float alpha, float emitterT, float cooling) { m_smokeSim.SetTemperatureParams(beta, alpha, emitterT, cooling); }
        const SmokeVolumeSim& GetSmokeSim() const { return m_smokeSim; }
        SmokeVolumeSim& GetSmokeSimMutable() { return m_smokeSim; } // debug readback (smoke.mesh)
        void  SetSmokeDissipation(float d) { m_smokeSim.SetDissipation(d); }
        void  SetSmokeVorticity(float v) { m_smokeSim.SetVorticity(v); }
        void  SetSmokeWind(float x, float y, float z, float strength) { m_smokeSim.SetWind(x, y, z, strength); }
        float GetSmokeWindStrength() const { return m_smokeSim.GetWindStrength(); }
        void  GetSmokeWindVelocity(float out[3]) const { m_smokeSim.GetWindVelocity(out); }
        // Wind-driven current of the water heightfield (W-3); its wind = smoke ambient wind + GetDynamicWind().
        const FluidHeightfieldSim::CurrentSettings& GetFluidCurrentSettings() const { return m_fluidSim.GetCurrentSettings(); }
        void  SetFluidCurrentSettings(const FluidHeightfieldSim::CurrentSettings& s) { m_fluidSim.SetCurrentSettings(s); }
        float GetFluidCurrentScale() const { return m_fluidSim.GetCurrentScale(); }
        const FluidHeightfieldSim::WindWaveSettings& GetFluidWindWaveSettings() const { return m_fluidSim.GetWindWaveSettings(); }
        void  SetFluidWindWaveSettings(const FluidHeightfieldSim::WindWaveSettings& s) { m_fluidSim.SetWindWaveSettings(s); }
        float GetFluidCellSize() const { return m_fluidSim.GetCellSize(); }
        float GetFluidOriginX() const { return m_fluidSim.GetOriginX(); }
        float GetFluidOriginZ() const { return m_fluidSim.GetOriginZ(); }
        uint32_t GetFluidCountX() const { return m_fluidSim.GetCountX(); }
        uint32_t GetFluidCountZ() const { return m_fluidSim.GetCountZ(); }
        // FG-1 water fog sheet: 2D fog over the heightfield, driven by the same wind as the current. Its
        // extinction is added to the VolumetricFog medium, so the fog pass must be enabled to see it.
        const Renderer::Settings::WaterFogSettings& GetWaterFogSettings() const { return m_waterFogSheet.GetSettings(); }
        void  SetWaterFogSettings(const Renderer::Settings::WaterFogSettings& s) { m_waterFogSheet.SetSettings(s); }
        Renderer::Settings::WaterFogStats GetWaterFogStats() const { return m_waterFogSheet.GetStats(); }
        const std::string& GetWaterFogError() const { return m_waterFogSheet.GetLastError(); }
        // FG-2 wind haze: 3D density around the camera carried by the wind, added to the VolumetricFog medium
        // (render.fog haze); the fog pass must be enabled to see it.
        const Renderer::Settings::WindHazeSettings& GetWindHazeSettings() const { return m_windHaze.GetSettings(); }
        void  SetWindHazeSettings(const Renderer::Settings::WindHazeSettings& s) { m_windHaze.SetSettings(s); }
        Renderer::Settings::WindHazeStats GetWindHazeStats() const { return m_windHaze.GetStats(); }
        const std::string& GetWindHazeError() const { return m_windHaze.GetLastError(); }
        bool IsWindHazeActive() const { return m_windHaze.IsActive(); }
        // Wind sources added at run time (FluidApp taps, fluid.wind). Advanced and handed to the smoke
        // sim once per frame in StepFrameTailSimulations.
        DynamicWindSources& GetDynamicWind() { return m_dynamicWind; }
        const DynamicWindSources& GetDynamicWind() const { return m_dynamicWind; }
        // Projected voxel wind (voxel.wind.overlay) added to the smoke's and the water fog's ambient wind,
        // handed to both once per frame in StepFrameTailSimulations. The buffers belong to the caller
        // (Application::Debug::VoxelWindFluidLink): clear this and wait for the GPU before freeing them.
        void  SetVoxelWindField(const VoxelWindFieldBinding& binding) { m_voxelWind = binding; }
        void  ClearVoxelWindField() { m_voxelWind = VoxelWindFieldBinding{}; }
        const VoxelWindFieldBinding& GetVoxelWindField() const { return m_voxelWind; }
        float GetSmokeVorticity() const { return m_smokeSim.GetVorticity(); }
        void  SetSmokeJacobiIterations(uint32_t n) { m_smokeSim.SetJacobiIterations(n); }
        uint32_t GetSmokeJacobiIterations() const { return m_smokeSim.GetJacobiIterations(); }
        void  SetSmokeGridSize(uint32_t x, uint32_t y, uint32_t z) { m_smokeSim.SetGridSize(x, y, z); }
        void  SetSmokeVolumeOrigin(float x, float y, float z) { m_smokeSim.SetOrigin(x, y, z); }
        void  SetSmokeCellSize(float s) { m_smokeSim.SetCellSize(s); }
        // Solid obstacle mask for the smoke grid; see SmokeVolumeSim::SetSolidMask.
        bool  SetSmokeSolidMask(const uint32_t* words, size_t count, bool clearField = true) { return m_smokeSim.SetSolidMask(words, count, clearField); }
        void  ClearSmokeSolidMask() { m_smokeSim.ClearSolidMask(); }
        bool  IsSmokeSolidActive() const { return m_smokeSim.IsSolidActive(); }
        uint32_t GetSmokeCountX() const { return m_smokeSim.GetCountX(); }
        uint32_t GetSmokeCountY() const { return m_smokeSim.GetCountY(); }
        uint32_t GetSmokeCountZ() const { return m_smokeSim.GetCountZ(); }
        float GetSmokeOriginX() const { return m_smokeSim.GetOriginX(); }
        float GetSmokeOriginY() const { return m_smokeSim.GetOriginY(); }
        float GetSmokeOriginZ() const { return m_smokeSim.GetOriginZ(); }
        float GetSmokeCellSize() const { return m_smokeSim.GetCellSize(); }

        float GetFluidRefractionStrength() const;
        void  SetFluidRefractionStrength(float s);
        // Debug spheres per heightfield cell (FluidDebugParticlesRenderPass). Enabling inserts the
        // pass after "FluidSurface"; the pass object carries the colour mode / ranges.
        bool  GetFluidDebugParticlesEnabled() const;
        void  SetFluidDebugParticlesEnabled(bool e);
        FluidDebugParticlesRenderPass* GetFluidDebugParticlesRenderPass() const { return m_passes.fluidDebugParticlesRenderPass.get(); }
        float GetFluidWaveSpeed()     const { return m_fluidSim.GetWaveSpeed(); }
        void  SetFluidWaveSpeed(float v)     { m_fluidSim.SetWaveSpeed(v); }
        float GetFluidDamping()       const { return m_fluidSim.GetDamping(); }
        void  SetFluidDamping(float d)       { m_fluidSim.SetDamping(d); }
        const FluidHeightfieldSim::SubstepStats& GetFluidSubstepStats() const { return m_fluidSim.GetSubstepStats(); }
        // Shader-visible SRV heap shared by the frame passes (bump allocator, never freed).
        const SrvDescriptorAllocator& GetSrvAllocator() const { return m_srvAllocator; }
        SrvDescriptorAllocator& GetSrvAllocator() { return m_srvAllocator; }
        bool  GetFluidSimEnabled()    const { return m_fluidSim.GetEnabled(); }
        void  SetFluidSimEnabled(bool e)     { m_fluidSim.SetEnabled(e); }
        void  InjectFluidSplash(float worldX, float worldZ, float radius = 0.5f, float strength = 1.0f)
        {
            m_fluidSim.InjectSplash({ worldX, worldZ, radius, strength });
        }
        // Re-inserts the fluid surface node into the current pass list.
        // Call after ClearRenderPasses()+AddRenderPass() sequences (e.g. RayMarchApp).
        void ReinsertFluidSurface();

        bool  GetParticlesEnabled()      const;
        void  SetParticlesEnabled(bool e);
        float GetParticleEmissionRate()  const { return m_particleSystem.GetEmissionRate(); }
        void  SetParticleEmissionRate(float v) { m_particleSystem.SetEmissionRate(v); }
        float GetParticleGravity()       const { return m_particleSystem.GetGravity(); }
        void  SetParticleGravity(float g)      { m_particleSystem.SetGravity(g); }
        float GetParticleDrag()          const { return m_particleSystem.GetDrag(); }
        void  SetParticleDrag(float d)         { m_particleSystem.SetDrag(d); }
        void  SetParticleEmitOrigin(float x, float y, float z) { m_particleSystem.SetEmitOrigin(x, y, z); }
        // Re-inserts the particle node into the current pass list.
        // Call after ClearRenderPasses()+AddRenderPass() sequences (e.g. RayMarchApp).
        void ReinsertParticles();

        bool GetCrowdEnabled() const;
        void SetCrowdEnabled(bool e);
        Crowd::CrowdSystem& GetCrowdSystem() { return m_crowdSystem; }
        CrowdRenderPass* GetCrowdRenderPass() { return m_passes.crowdRenderPass.get(); }
        // Editor wireframe view: the pass is only inserted into the graph once enabled.
        bool GetWireframeOverlayEnabled() const;
        void SetWireframeOverlayEnabled(bool e);
        // Decals: 0 off, 1 deferred (DeferredDecalRenderPass, inserted on first use), 2 clustered forward
        // (LightSystem bins the pass's list into LightCB; the surface shaders blend it). The decal list lives on
        // the pass and is kept while off.
        int GetDecalMode() const;
        void SetDecalMode(int mode);
        ClusteredDecalStats GetClusteredDecalStats() const { return m_lightSystem.GetClusteredDecalStats(); }
        DeferredDecalRenderPass* GetDeferredDecalRenderPass() { return m_passes.deferredDecalRenderPass.get(); }
        GBufferDebugView GetGBufferDebugView() const { return m_settings.gBufferDebugView; }
        void SetGBufferDebugView(GBufferDebugView view)
        {
            m_settings.SetGBufferDebugView(view);
        }
        void CycleGBufferDebugView(int delta = 1)
        {
            m_settings.CycleGBufferDebugView(delta);
        }
        float GetDeltaTime() const { return m_deltaTime; }
        bool GetRuntimeAOEnabled() const { return m_settings.runtimeAoEnabled; }
        void SetRuntimeAOEnabled(bool enabled) { m_settings.runtimeAoEnabled = enabled; }
        // runtimeAoEnabled is the master switch for every runtime (non-material) AO path, on all
        // four backends: false collapses the mode to MaterialOnly rather than being OR-ed with it.
        // The D3D12 paths already folded the flag in this direction (RendererDrawCallbacks.cpp,
        // RendererPassServices.cpp); the native backends ORed the two instead, so `render.runtimeao 0`
        // left SSAO running whenever aoMode was anything but MaterialOnly and the A/B was blind.
        // Single-sourcing the expression here is what keeps the two families from drifting again.
        RendererEnums::AmbientOcclusionMode GetEffectiveAmbientOcclusionMode() const
        {
            return m_settings.runtimeAoEnabled
                ? m_settings.ambientOcclusionMode
                : RendererEnums::AmbientOcclusionMode::MaterialOnly;
        }
        float GetRuntimeAORadius() const { return m_settings.runtimeAoRadius; }
        // SSAO stability options (noise / blur / pixel radius floor / temporal accumulation). Defaults = old SSAO.
        void SetSsaoStability(const SsaoStabilitySettings& settings);
        const SsaoStabilitySettings& GetSsaoStability() const { return m_ssaoStability; }
        bool IsSsaoTemporalInGraph() const { return HasRenderPass("SSAOTemporal"); }
        // Directional contact shadow denoise (ContactShadowRenderPass): mask + bilateral blur read by
        // DeferredLighting. Off = the old inline, unfiltered march. Default on.
        void SetContactShadowBlurEnabled(bool enabled) { m_contactShadowBlurEnabled = enabled; }
        bool GetContactShadowBlurEnabled() const { return m_contactShadowBlurEnabled; }
        bool IsContactShadowMaskActive() const { return m_contactShadowMaskActiveThisFrame; }
        // Screen-space subsurface scattering for ShadingModel::Subsurface (`render.sss`, DX12 deferred only):
        // the lighting pass splits their diffuse off and SubsurfaceScatteringRenderPass blurs it back in.
        // maxRadius = largest scattering distance in metres; materials store per-channel ratios of it.
        // Default on: without Subsurface materials the image does not change.
        void SetSubsurfaceEnabled(bool enabled) { m_subsurfaceEnabled = enabled; }
        bool GetSubsurfaceEnabled() const { return m_subsurfaceEnabled; }
        void SetSubsurfaceMaxRadius(float metres) { m_subsurfaceMaxRadius = metres; }
        float GetSubsurfaceMaxRadius() const { return m_subsurfaceMaxRadius; }
        // Sun light through thin Subsurface parts, thickness from the raster CSM (only while the blur is active).
        void SetSubsurfaceTransmission(bool enabled) { m_subsurfaceTransmission = enabled; }
        bool GetSubsurfaceTransmission() const { return m_subsurfaceTransmission; }
        bool IsSubsurfaceActive() const { return m_subsurfaceActiveThisFrame; }
        void SetRuntimeAORadius(float r) { m_settings.SetRuntimeAORadius(r); }
        float GetRuntimeAOBias() const { return m_settings.runtimeAoBias; }
        void SetRuntimeAOBias(float b) { m_settings.runtimeAoBias = b; }
        float GetRuntimeAOIntensity() const { return m_settings.runtimeAoIntensity; }
        void SetRuntimeAOIntensity(float i) { m_settings.SetRuntimeAOIntensity(i); }
        float GetRuntimeAOThickness() const { return m_settings.runtimeAoThickness; }
        void SetRuntimeAOThickness(float t) { m_settings.SetRuntimeAOThickness(t); }
        uint32_t GetRuntimeAOQuality() const { return m_settings.runtimeAoQuality; }
        void SetRuntimeAOQuality(uint32_t q) { m_settings.SetRuntimeAOQuality(q); }
        bool GetSSAOEnabled() const { return GetRuntimeAOEnabled(); }
        void SetSSAOEnabled(bool enabled) { SetRuntimeAOEnabled(enabled); }
        float GetSSAORadius() const { return GetRuntimeAORadius(); }
        void SetSSAORadius(float r) { SetRuntimeAORadius(r); }
        float GetSSAOBias() const { return GetRuntimeAOBias(); }
        void SetSSAOBias(float b) { SetRuntimeAOBias(b); }
        float GetSSAOIntensity() const { return GetRuntimeAOIntensity(); }
        void SetSSAOIntensity(float i) { SetRuntimeAOIntensity(i); }
        float GetSSAOThickness() const { return GetRuntimeAOThickness(); }
        void SetSSAOThickness(float t) { SetRuntimeAOThickness(t); }
        uint32_t GetSSAOQuality() const { return GetRuntimeAOQuality(); }
        void SetSSAOQuality(uint32_t q) { SetRuntimeAOQuality(q); }
        uint32_t GetSwrtAoSampleCount() const { return m_settings.swrtAoSampleCount; }
        void SetSwrtAoSampleCount(uint32_t count)
        {
            m_settings.SetSwrtAoSampleCount(count);
        }
        const SwrtAoDenoiseSettings& GetSwrtAoDenoise() const { return m_settings.swrtAoDenoise; }
        void SetSwrtAoDenoise(const SwrtAoDenoiseSettings& settings) { m_settings.swrtAoDenoise = settings; }
        bool GetRuntimeAoGtaoDepthMips() const { return m_settings.runtimeAoGtaoDepthMips; }
        void SetRuntimeAoGtaoDepthMips(bool enabled) { m_settings.runtimeAoGtaoDepthMips = enabled; }
        bool GetRuntimeAoGtaoBentNormal() const { return m_settings.runtimeAoGtaoBentNormal; }
        void SetRuntimeAoGtaoBentNormal(bool enabled) { m_settings.runtimeAoGtaoBentNormal = enabled; }
        bool GetVsmBlurEnabled() const { return m_settings.vsmBlurEnabled; }
        void SetVsmBlurEnabled(bool enabled) { m_settings.vsmBlurEnabled = enabled; }
        float GetSkyAmbientIntensity() const { return m_settings.skyAmbientIntensity; }
        bool  HasEnvironmentDiffuseSh() const { return m_skybox.HasDiffuseShCoefficients(); }
        void  SetSkyAmbientIntensity(float v) { m_settings.SetSkyAmbientIntensity(v); }
        bool  GetSkyAmbientSpecular() const { return m_settings.skyAmbientSpecular; }
        void  SetSkyAmbientSpecular(bool enabled) { m_settings.skyAmbientSpecular = enabled; }
        bool  GetSkyAmbientProbeVisibility() const { return m_settings.skyAmbientProbeVisibility; }
        void  SetSkyAmbientProbeVisibility(bool enabled) { m_settings.skyAmbientProbeVisibility = enabled; }
        float GetSkyAmbientProbeVisibilityMin() const { return m_settings.skyAmbientProbeVisibilityMin; }
        void  SetSkyAmbientProbeVisibilityMin(float value) { m_settings.skyAmbientProbeVisibilityMin = value; }
        // GI probe miss radiance scale (RenderSettings::giSkyRadianceScale); next bake.
        float GetGISkyRadianceScale() const { return m_settings.giSkyRadianceScale; }
        void  SetGISkyRadianceScale(float v) { m_settings.SetGISkyRadianceScale(v); }
        const float* GetSkyAmbientSkyColor() const { return m_settings.skyAmbientSkyColor; }
        const float* GetSkyAmbientGroundColor() const { return m_settings.skyAmbientGroundColor; }
        void  SetSkyAmbientColors(const float sky[3], const float ground[3])
        {
            for (int i = 0; i < 3; ++i) {
                m_settings.skyAmbientSkyColor[i] = sky[i] < 0.0f ? 0.0f : sky[i];
                m_settings.skyAmbientGroundColor[i] = ground[i] < 0.0f ? 0.0f : ground[i];
            }
        }
        float GetAoMinOcclusion() const { return m_settings.aoMinOcclusion; }
        void  SetAoMinOcclusion(float v)
        {
            m_settings.SetAoMinOcclusion(v);
        }
        float GetAoDirectLightingStrength() const { return m_settings.aoDirectLightingStrength; }
        void  SetAoDirectLightingStrength(float v)
        {
            m_settings.SetAoDirectLightingStrength(v);
        }
        PunctualLightFalloff GetPunctualLightFalloff() const { return m_settings.punctualLightFalloff; }
        void SetPunctualLightFalloff(PunctualLightFalloff v)
        {
            m_settings.SetPunctualLightFalloff(v);
            m_lightSystem.SetPunctualLightFalloff(m_settings.punctualLightFalloff);
        }
        // Debug-only (`render.localshadowslots`, not saved): how spot / point shadow slots are chosen.
        LightSystem::LocalShadowSlotMode GetLocalShadowSlotMode() const { return m_lightSystem.GetLocalShadowSlotMode(); }
        void SetLocalShadowSlotMode(LightSystem::LocalShadowSlotMode mode) { m_lightSystem.SetLocalShadowSlotMode(mode); }
        int GetPointShadowSlot(size_t lightIndex) const { return m_lightSystem.GetPointShadowSlot(lightIndex); }
        // Debug-only (`render.localshadowatlas`, not saved, DX12): spot / point shadows in one atlas (task 20261204).
        bool IsLocalShadowAtlasEnabled() const { return m_lightSystem.IsLocalShadowAtlasEnabled(); }
        void SetLocalShadowAtlasEnabled(bool enabled) { m_lightSystem.SetLocalShadowAtlasEnabled(enabled); }
        LightSystem::LocalShadowAtlasStats GetLocalShadowAtlasStats() const { return m_lightSystem.GetLocalShadowAtlasStats(); }
        // Debug-only (`render.shadowsourceangle`, not saved, DX12 PBR): directional PCSS source angle in degrees.
        float GetDirectionalSourceAngleDegrees() const { return m_lightSystem.GetDirectionalSourceAngleDegrees(); }
        void SetDirectionalSourceAngleDegrees(float degrees) { m_lightSystem.SetDirectionalSourceAngleDegrees(degrees); }
        // Debug-only (`light.area`, not saved, DX12 deferred PBR): LTC rect / tube area lights and their on/off.
        std::vector<LightSystem::AreaLight>& GetAreaLights() { return m_lightSystem.GetAreaLights(); }
        bool AreAreaLightsEnabled() const { return m_lightSystem.AreAreaLightsEnabled(); }
        void SetAreaLightsEnabled(bool enabled) { m_lightSystem.SetAreaLightsEnabled(enabled); }
        // IES profile slot for a point / spot light proxy (LightSystem::LoadIesProfile; 0 = failed, see *error).
        uint32_t LoadIesProfile(const std::string& path, std::string* error = nullptr) { return m_lightSystem.LoadIesProfile(path, error); }
        // Debug-only (`render.shadowatlas`, not saved, DX12): directional cascades in one atlas with the
        // far two at half size, or the 4-slice array. The texture is rebuilt before the next frame.
        bool GetDirectionalShadowAtlasRequested() const { return m_lightSystem.IsDirectionalShadowAtlasRequested(); }
        void SetDirectionalShadowAtlasRequested(bool v) { m_lightSystem.SetDirectionalShadowAtlasRequested(v); }
        ShadowMapManager::DirectionalShadowLayout GetWantedDirectionalShadowLayout() const { return m_lightSystem.GetWantedDirectionalShadowLayout(); }
        const ShadowMapManager& GetDirectionalShadowMapManager() const { return m_lightSystem.GetShadowMapManager(); }
        DirectionalLightSettings GetDirectionalLightSettings() const;
        void SetDirectionalLightSettings(const DirectionalLightSettings& settings);
        float GetShadowDistance() const { return m_lightSystem.GetShadowDistance(); }
        void SetShadowDistance(float v) { m_lightSystem.SetShadowDistance(v); }
        // Debug/measurement: shadow passes still run and clear their maps, but draw no casters.
        bool GetSkipShadowCasters() const { return m_skipShadowCasters; }
        void SetSkipShadowCasters(bool v) { m_skipShadowCasters = v; }
        // Debug/measurement (`render.shadowalphamask`): false draws glTF MASK casters with the plain
        // (unclipped) shadow PSO, for an on/off image diff of the alpha-tested shadow.
        bool GetShadowAlphaMask() const { return m_shadowAlphaMask; }
        void SetShadowAlphaMask(bool v) { m_shadowAlphaMask = v; }
        // Debug/measurement (`render.cull`): rasterizer cull mode of the vertex-path GBuffer and the
        // plain shadow-depth PSOs (DX12 only; see RasterCullSelection for what is not covered).
        RasterCullSelection GetGBufferCull() const { return m_pipelineStateCache.GetGBufferCull(); }
        RasterCullSelection GetShadowCull() const { return m_pipelineStateCache.GetShadowCull(); }
        void SetGBufferCull(RasterCullSelection cull) { m_pipelineStateCache.SetGBufferCull(cull); }
        void SetShadowCull(RasterCullSelection cull) { m_pipelineStateCache.SetShadowCull(cull); }
        // Debug/measurement (`render.prepass`): depth-only prepass + EQUAL-test GBuffer (DX12 vertex path).
        bool GetDepthPrepass() const { return m_pipelineStateCache.GetDepthPrepass(); }
        bool IsDepthPrepassAvailable() const { return m_pipelineStateCache.IsDepthPrepassAvailable(); }
        void SetDepthPrepass(bool enable) { m_pipelineStateCache.SetDepthPrepass(enable); }
        std::vector<PointLight>& GetPointLights() { return m_lightSystem.GetPointLights(); }
        const std::vector<PointLight>& GetPointLights() const { return m_lightSystem.GetPointLights(); }
        std::vector<SpotLight>& GetSpotLights() { return m_lightSystem.GetSpotLights(); }
        const std::vector<SpotLight>& GetSpotLights() const { return m_lightSystem.GetSpotLights(); }
        void* GetNativeDeviceHandle() const { return m_device ? m_device->GetNativeDeviceHandle() : nullptr; }
        void* GetNativeGraphicsQueueHandle() const { return m_device ? m_device->GetNativeGraphicsQueueHandle() : nullptr; }
        const RhiBackendCapabilities& GetBackendCapabilities() const;
        // What the running backend and GPU can actually do, resolved once after the device
        // exists. The UI reads this to grey out controls whose feature cannot run here.
        const BackendFeatureSupport& GetFeatureSupport() const { return m_featureSupport; }
        bool SupportsFeatureRenderPasses() const { return GetBackendCapabilities().supportsFeatureRenderPasses; }
        bool SupportsD3D12OverlayRendering() const { return GetBackendCapabilities().supportsD3D12CompatibilitySurface; }
        // Whether a UI overlay can be drawn at all this run, on either path: the D3D12 one where
        // the app hands us a command list, or the native one where the backend calls the overlay
        // back from inside its own frame.
        bool SupportsUIOverlay() const;
        // The overlay the native backends call back into. Ignored on the D3D12 path, which keeps
        // taking its OverlayRenderCallback per frame.
        void SetFrameOverlay(IRhiFrameOverlay* overlay) { m_frameOverlay = overlay; }
        void SetFrameComputeHook(FrameComputeHookSlot slot, FrameComputeHook hook)
        {
            m_frameComputeHooks[static_cast<size_t>(slot)] = std::move(hook);
        }
        // View framework V2 (DX12 raster path only): while enabled, the frame is rendered at
        // width x height into an off-screen texture (ViewOutputTarget) instead of the swap chain
        // buffer, and the swap chain buffer only gets the UI, which shows that texture in a dock
        // area. A size change waits for the GPU and reallocates the size-dependent targets, like a
        // window resize. Disabling goes back to window-size rendering into the swap chain.
        // V3-1: `slots` (1 or 2) view textures of the same size; SelectViewOutputSlot picks which one
        // this frame renders into (Scene / Game side by side, drawn on alternate frames).
        void SetViewOutput(bool enabled, UINT width = 0, UINT height = 0, UINT slots = 1);
        // Call before Render. A slot change drops the temporal histories (scene-colour history,
        // SSAO temporal), which would otherwise reproject the other view's previous frame.
        void SelectViewOutputSlot(UINT slot);
        UINT GetViewOutputSlotCount() const { return m_viewOutputEnabled ? m_viewOutputSlots : 0; }
        UINT GetViewOutputSlot() const { return m_viewOutputSlot; }
        bool IsViewOutputEnabled() const { return m_viewOutputEnabled; }
        // Null while disabled; replaced on every size change (Generation). Default: the slot being rendered.
        ID3D12Resource* GetViewOutputResource() const { return GetViewOutputResource(m_viewOutputSlot); }
        ID3D12Resource* GetViewOutputResource(UINT slot) const
        {
            return m_viewOutputEnabled && slot < m_viewOutputSlots ? m_viewOutputs[slot].Get() : nullptr;
        }
        unsigned GetViewOutputGeneration(UINT slot = 0) const { return slot < 2 ? m_viewOutputs[slot].Generation() : 0; }
        UINT GetViewOutputWidth() const { return m_viewOutputEnabled ? m_viewOutputs[0].Width() : 0; }
        UINT GetViewOutputHeight() const { return m_viewOutputEnabled ? m_viewOutputs[0].Height() : 0; }
        bool SupportsViewOutput() const;
        // What an ImGui renderer backend needs to attach to the running device. False when the
        // backend has none (the D3D12 path answers false; it is driven by the callback instead).
        bool GetOverlayDeviceContext(RhiOverlayDeviceContext& context) const;
        ID3D12Device* GetNativeDevice() const { return m_device ? m_device->GetDevice() : nullptr; }
        // RHI view of the device for code that only needs IRhiDevice (e.g. Voxel::GpuSurfaceVoxelizer).
        IRHIDevice* GetRhiDevice() const { return m_device.get(); }

        // Virtual shadow map (RendererVirtualShadow.cpp, `render.vsm`). The frame path (VSM-V3b) fills
        // the page pool every frame from the scene depth and the static casters; DX12 only.
        bool SetVirtualShadowFrameEnabled(bool enabled, std::string& outError);
        bool IsVirtualShadowFrameEnabled() const;
        std::string DescribeVirtualShadowStatus() const;
        // One-shot GPU checks against the CPU references (`render.vsm gpu|raster`), on the frame
        // renderer's device-lifetime builder / rasterizer.
        std::string RunVirtualShadowCheck(bool raster, uint32_t width, uint32_t height);

        // Surface cache S2 (GlobalIlluminationSurfaceCache.cpp, via m_gi). The renderer owns the latest mesh-card build;
        // the `surfacecache` command builds it on a thread and hands it over. LightSurfaceCacheSun
        // traces one SWRT shadow ray per card texel toward the current sun (one-shot submit + wait)
        // into scene->sun. While the SWRT BVH does not exist yet it asks the frame tail to build it
        // (StepSurfaceCacheBvh) and returns false with `outPending` set; call it again later.
        void SetSurfaceCacheScene(std::shared_ptr<SurfaceCache::SurfaceCacheScene> scene);
        std::shared_ptr<SurfaceCache::SurfaceCacheScene> GetSurfaceCacheScene() const { return m_gi.GetSurfaceCacheScene(); }
        bool LightSurfaceCacheSun(const SurfaceCache::SurfaceCacheSunSettings& settings, bool& outPending, std::string& outError);
        // Lightmap L2 (via m_gi): the same sun rays on the lightmap UV2 texels of the latest `lightmap scene`
        // build, then uploaded to LightmapResolveRenderPass. Same pending rule as LightSurfaceCacheSun.
        // Mode 0 = off, 1 = the baked visibility replaces the sun shadow (CSM / contact), 2 = the baked
        // N.L x visibility replaces the sun diffuse of Standard PBR pixels (specular keeps the runtime shadow).
        void SetLightmapScene(std::shared_ptr<Lightmap::LightmapScene> scene);
        std::shared_ptr<Lightmap::LightmapScene> GetLightmapScene() const { return m_gi.GetLightmapScene(); }
        bool BakeLightmapSun(const SurfaceCache::SurfaceCacheSunSettings& settings, bool& outPending, std::string& outError);
        void SetLightmapMode(uint32_t mode) { m_lightmapMode = mode > 2u ? 0u : mode; }
        uint32_t GetLightmapMode() const { return m_lightmapMode; }
        bool IsLightmapScreenActive() const { return m_lightmapScreenActiveThisFrame; }
        ID3D12CommandQueue* GetNativeCommandQueue() const { return m_device ? m_device->GetCommandQueue().Get() : nullptr; }
        bool IsHardwareRayTracingSupported() const;
        const RayTracingStats& GetRayTracingStats() const { return m_rayTracing.Stats(); }
        Format GetBackBufferFormat() const { return DXGI_FORMAT_R8G8B8A8_UNORM; }
        Format GetDepthFormat() const { return DXGI_FORMAT_D32_FLOAT; }
        UINT GetBackBufferCount() const { return 2; }

    private:
        // dynamicVerticesOnly: draw only DrawItem::dynamicVertices items (the ones the cluster path skips).
        // gbufferPass: the caller bound the opaque GBuffer PSO, so `render.cull gbuffer=material` may
        // switch it per item (the toon outline / wireframe passes reuse the loop with their own PSO).
        using DrawSceneItemsCallback = std::function<void(bool drawTransparent, bool dynamicVerticesOnly, bool gbufferPass)>;
        using DrawShadowItemsCallback = std::function<void(const LightSystem::ShadowPassContext&)>;

        struct DeferredUploadBatch
        {
            CommandAllocator allocator;
            CommandList commandList;
            std::vector<Resource> uploadResources;
            UINT64 retireFenceValue = 0;
        };

        void RetireDeferredUploadBatches();
        // Hands the sky / IBL staging resources the previous Render() recorded copies from to
        // m_deferredUploadBatches behind a fence signalled now, i.e. after that frame's list was submitted.
        void RetireFrameEnvironmentUploads();
        // Non-DX12 backends draw their whole frame through ExecuteBackendFrame and never touch
        // the render-pass graph that the rest of Render() builds, so this path is a distinct
        // responsibility from Render() and lives in its own file, RendererNativeFrame.cpp.
        // Returns true when it fully handled the frame (Render() should return immediately)
        // and false when Render() should fall through to the render-pass graph path.
        bool RenderNativeBackendFrame(const OverlayRenderCallback& overlay);
        // Waits (if needed) for the GPU to finish the previous frame's compute work
        // that used the given frame-buffer slot's compute allocator/command list,
        // so it is safe to Reset(). Safe to call on frames that submitted no compute
        // work (the fence value for an unused slot never advances past what the wait
        // already satisfied). Returns false only on a wait failure.
        bool WaitForComputeFrameFence(UINT frameIndex);
        // The other half of that same cross-queue fence protocol: closes this frame's compute
        // command list, executes it on the compute queue and signals the fence value that a
        // later frame's WaitForComputeFrameFence() waits on before reusing this slot. The wait
        // and the signal are one responsibility and share the same members, so both live in
        // RendererComputeQueue.cpp rather than being split across the frame code that calls them.
        void SubmitFrameComputeCommands(CommandList* computeCmdList, UINT computeSlot);
        // View framework V3-2a (RendererFrameGraph.cpp): Render() split into what runs per view and
        // what runs once per frame. RecordFrameView ensures/imports the targets, builds the draw
        // callbacks and pass services, runs the graph and captures the scene-colour history.
        // Aborted = a target could not be ensured (the frame is dropped without a present, as
        // before); GraphFailed = pass registration or execution failed (present the UI only).
        enum class FrameViewResult { Recorded, GraphFailed, Aborted };
        FrameViewResult RecordFrameView(FrameRenderContext& context);
        // BeginClusterFrameUpdate has run this frame and EndClusterFrameUpdate is still due.
        bool m_clusterFrameUpdateOpen = false;
        // Views recorded in the current frame and the one being recorded (V3-2b). Still 1 and 0:
        // nothing records a second view yet; the light CB slot and the camera CB budget follow them.
        UINT m_frameViewCount = 1;
        UINT m_frameViewIndex = 0;
        // Once per frame after the views: fluid/smoke/particle/crowd steps, the frame compute hook
        // and the GI bake step, which must not run once per view.
        void StepFrameTailSimulations(FrameRenderContext& context);
        // Present with the UI over the view texture(s) (PresentFrame) or with the UI alone.
        void PresentFrame(const OverlayRenderCallback& overlay, CommandList* cmdList, UINT backIndex);
        void PresentFrameWithoutScene(const OverlayRenderCallback& overlay, CommandList* cmdList, UINT backIndex);
        void ApplySwrtModeSetting()
        {
            using SwrtMode = GpuSoftwareRayTracer::SwrtMode;
            m_rayTracing.SoftwareTracer().SetMode(m_settings.swrtUseReSTIR ? SwrtMode::ReSTIR : SwrtMode::Legacy);
        }
        // Render()'s frame-graph construction was originally one ~1400-line function body.
        // These two stages build closures (draw callbacks, render-pass services, the
        // cross-queue graphics-node rotation callbacks) that the render-pass graph keeps
        // invoking well after the stage that built them returns, so each is a distinct
        // responsibility from the rest of Render() and lives in its own file -- see
        // FrameRenderContext.h for how the two share frame-local state with each other and
        // with Render() itself without those closures capturing dangling locals.
        // Stage 4 (RendererDrawCallbacks.cpp): draw-callback construction and the
        // per-frame software ray-traced shadow/reflection/AO feature-gate resolution.
        void PrepareFrameDrawCallbacks(FrameRenderContext& context);
        // Binds the albedo SRV (root 0) read by ShadowAlphaMask_PS, falling back like the GBuffer callbacks.
        void BindShadowAlphaMaskAlbedo(D3D12CommandListRhiEncoder& enc, Texture* texture);
        // Stage 5 (RendererPassServices.cpp): render-pass input/service construction and
        // the render-graph execute context Render() hands to RegisterPassesToRenderGraph.
        void BuildFramePassInputsAndServices(FrameRenderContext& context);
        // The once-per-frame GPU-driven cluster preparation (RendererClusterFrame.cpp), which
        // is not a stage of the pass graph at all: it is a property of the frame, so it runs
        // before the graph (Begin) and closes after it (End) instead of inside a pass. Begin
        // records the page-pool copies on cmdList, so it has to precede every view that reads
        // the pool -- the directional-shadow cascades first.
        void BeginClusterFrameUpdate(CommandList* cmdList, UINT backIndex, bool clusterPathActive);
        void EndClusterFrameUpdate();
        // Sizes this frame's per-draw camera constant buffer (RendererCameraBudget.cpp).
        // Reads the directional/point shadow configuration and the scene's static and skinned
        // draw-item counts to work out how many camera-constant slots this frame's recording
        // will push, then grows the frame's buffer to fit. It is a budgeting decision made from
        // settings and scene counts alone: it records no commands and touches neither the
        // render graph nor any pass, which is why it is not part of the frame-graph code.
        void EnsureFrameCameraConstantBuffers(RendererFrameCoordinator::FrameContext& frame);
        // Ensures this frame's render targets exist at the current viewport size and declares
        // them -- scene color, the transmission and OIT targets, the optional SSR targets, the
        // GBuffer and SSAO targets, plus the back buffer and scene depth -- to the render graph
        // as external resources (RendererFrameTargets.cpp). Like the camera budget above this
        // only reserves and publishes resources; the commands that use them are recorded later.
        // Returns false when a target the frame cannot proceed without is missing or could not
        // be created, in which case Render() must abandon the frame.
        bool EnsureAndImportFrameTargets(UINT backIndex);
        // Pushes this frame's settings into the screen-space post-process passes (light shafts,
        // lens flare, FXAA), inserting each into the pass registry on first use
        // (RendererPostProcessPasses.cpp). Configuring passes from settings is a separate
        // responsibility from importing resources, and it touches a different set of state
        // (the pass registry, the pass objects and the SRV allocator -- never the render graph).
        void ConfigurePostProcessPasses(UINT backIndex);
        RenderPassExecutionPolicy BuildRenderPassExecutionPolicy(bool useShadowTessPath);
        // render.meshshader on and its pipeline usable; the policy also waits for the cluster build (Renderer.cpp).
        bool IsClusterPathAvailable();
        // Stage 4e-2: WaterCausticsCB constants and buffers for DeferredLighting (all zero / unbound when off).
        void FillWaterCausticsInputs(RenderPassLightingData& lighting) const;
        void FillUnderwaterInputs(RenderPassLightingData& lighting, const float* cameraPos) const;
        RenderPassFrameInputs BuildRenderPassFrameInputs(CommandList* cmdList,
                                                         IRhiCommandEncoder* commandEncoder,
                                                         RendererFrameCoordinator::FrameContext* frame,
                                                         D3D12_GPU_VIRTUAL_ADDRESS lightCbGpu,
                                                         GpuDescriptorHandle defaultAoSrv);
        RenderPassExecutionServices BuildRenderPassExecutionServices(const DrawSceneItemsCallback& drawItems,
                                                                     const DrawShadowItemsCallback& drawShadowItems,
                                                                     bool useMeshShader);
        bool HasRenderPass(std::string_view tag) const;
        void EnsureVolumetricCloudPassInserted();
        // Initializes the cloud noise table and advances its background bake (once per frame).
        void TickVolumetricCloudNoise();
        // Inserts the mesh-shader (virtual-geometry cluster) pass into the graph right after
        // OpaqueGBuffer if the mesh-shader PSO/root signature are available and not already
        // present. Idempotent; safe to call before init (no-op).
        void EnsureMeshShaderPassInserted();
        // Inserts the debug probe-grid pass into the graph after Skybox/Lighting if it is
        // initialized and not already present. Idempotent; safe to call before init (no-op).
        void EnsureDebugProbeGridPassInserted();
        // Inserts the fluid surface pass into the graph after Skybox/Lighting if it is
        // initialized and not already present. Idempotent; safe to call before init (no-op).
        void EnsureFluidSurfacePassInserted();
        void EnsureFluidDebugParticlesPassInserted();
        void EnsureFluidBackdropCopyInserted();
        void EnsureSmokeVolumePassInserted();
        void EnsureParticleVolumePassInserted();
        void EnsureParticlePassInserted();
        void EnsureCrowdPassInserted();
        void EnsureWireframeOverlayPassInserted();
        void EnsureDeferredDecalPassInserted();
        void EnsureSsaoTemporalPassInserted();
        void EnsureVirtualShadowPassInserted();
        void EnsureContactShadowPassesInserted();
        void EnsureSwrtAmbientOcclusionPassInserted();
        void EnsureSwrtReSTIRLightingPassInserted();
        void EnsureToonEdgePassInserted();
        void EnsureVolumetricFogPassInserted();
        void EnsureAerialPerspectivePassInserted();
        // Runs every Ensure*Inserted above that re-adds a tag-inserted pass; the presets and SetRenderPassSequence
        // rebuild the graph from RenderPassType entries and call this so no tag pass is lost on the way.
        void EnsureTaggedPassesInserted();
        // AP-1: gives the atmosphere this frame's camera before it records (RenderFrame).
        void UpdateAerialPerspectiveCamera();
        // Per frame, from EnsureAndImportFrameTargets: the passes, the light CB flag and the inputs follow it.
        void SetContactShadowMaskActive(bool active);
        // Same, for the lightmap screen resolve (`lightmap mode`).
        void SetLightmapScreenActive(bool active);
        // Same, for the subsurface split and blur (`render.sss`).
        void SetSubsurfaceActive(bool active);
        void EnsureSubsurfacePassesInserted();
        void EnsureLightmapResolvePassInserted();
        // Creates and initializes m_passes.oceanSurfaceRenderPass on first use (false if the pipeline failed).
        bool EnsureOceanSurfacePass();
        void EnsureOceanSurfacePassInserted();
        void EnsureFoamSpritePassInserted();
        void EnsureFireworkSpritePassInserted();
        void EnsureGaussianSplatPassInserted();
        bool EnsureUnderwaterPasses();
        void EnsureUnderwaterPassesInserted();

        void TransitionBackBufferToRenderTarget(CommandList* cmdList, UINT backIndex);
        void ClearAndBindMainTargets(CommandList* cmdList, UINT backIndex);
        void BindMainTargets(CommandList* cmdList, UINT backIndex);
        void TransitionBackBufferToPresent(CommandList* cmdList, UINT backIndex);
        bool CompositeSoftwareReflections(CommandList* cmdList,
                                          UINT backIndex,
                                          D3D12_GPU_VIRTUAL_ADDRESS lightCbGpu);
        bool CopySceneColorForTransmission(CommandList* cmdList);
        bool ToneMapSceneColor(CommandList* cmdList, UINT backIndex);
        void CaptureSceneColorHistory(CommandList* cmdList, UINT backIndex);
        // Bracketed around the frame submission by SubmitAndPresent: the first records the
        // back-buffer copy while the command list is still open, the second waits for the
        // GPU and encodes the PNG once that command list has actually run.
        void RecordPendingScreenshotCopy(CommandList* cmdList, UINT backIndex);
        void ResolvePendingScreenshot();
        void SubmitAndPresent(CommandList* cmdList, UINT frameIndex);
        Texture* CreateTextureFromRgba8Data(const CpuTextureRgba8& src, CommandList* cmdList,
                                            std::vector<Resource>& uploads);
        // From Render()'s tail (RendererGI.cpp): advance a requested GI probe bake by one frame
        // (GlobalIlluminationSystem::StepBake), and keep the SWRT BVH updated while
        // LightSurfaceCacheSun waits for it. Both are no-ops unless a request is pending.
        void StepGIBake(CommandList* cmdList);
        void StepSurfaceCacheBvh(CommandList* cmdList);
        std::unique_ptr<IRHIDevice> m_device;
        RendererReadyState m_readyState;
        RenderPipelineStateCache m_pipelineStateCache;
        RendererFrameCoordinator m_frameCoordinator;
        MeshBuffer m_meshBuffer;
        SkinnedMeshBuffer m_skinnedMeshBuffer;
        DrawCommandBuilder m_drawCommandBuilder;
        Skybox m_skybox;
        LightSystem m_lightSystem;
        RenderGraph m_renderGraph;
        RenderPassBuilderCatalog m_renderPassBuilderCatalog;
        RenderEnginePasses m_passes;
        bool m_contactShadowBlurEnabled = true;
        std::unique_ptr<FroxelFogVolume> m_froxelFogVolume;
        // RP-1/RP-2 reflection probes.
        ReflectionProbeSystem m_reflectionProbes;
        // Called by Render(): before the frame (restore the size / swap in the face camera) and after a
        // recorded view (copy SceneColor into the current face). See RendererReflectionProbe.cpp.
        void BeginReflectionProbeFrame();
        void EndReflectionProbeFrame(CommandList* cmdList);
        // Temporal upscaling inputs (RendererTemporalUpscale.cpp): called by Render() after
        // BeginReflectionProbeFrame. Re-applies the render size when renderScale changed, applies the
        // Halton jitter to m_cameraState and prepares the motion vector pass.
        void BeginTemporalUpscaleFrame();
        // renderScale clamped to 0.25..1, or 1 while a reflection probe capture needs face-sized targets.
        float GetEffectiveRenderScale() const;
        // True while a reflection probe capture runs or the hardware ray tracing path is selected: scale 1,
        // no jitter, no motion vectors, history dropped.
        bool IsTemporalUpscaleSuspended() const;
        // Output (swap chain / view output) size: the tone map and the passes after it draw at this size,
        // everything before them at m_viewport = output x GetEffectiveRenderScale().
        UINT m_outputWidth = 0;
        UINT m_outputHeight = 0;
        Viewport m_outputViewport{};
        Rect m_outputScissorRect{};
        float m_appliedRenderScale = 1.0f;
        uint32_t m_jitterFrameIndex = 0;
        uint32_t m_jitterPhaseCount = 0;
        float m_jitterPixels[2] = {};
        float m_prevUnjitteredPV[16] = {};
        bool m_motionVectorHistoryValid = false;
        // SDK upscaler run by ToneMapSceneColor (created on first use); active / reset are this frame's.
        std::shared_ptr<TemporalUpscaler> m_temporalUpscaler;
        bool m_temporalUpscalerActive = false;
        bool m_temporalUpscalerReset = false;
        // Backend / render path half of "can capture" (the system adds whether its capture initialized).
        bool CanCaptureReflectionProbes() const;
        bool m_contactShadowMaskActiveThisFrame = false;
        uint32_t m_lightmapMode = 0u;
        bool m_lightmapScreenActiveThisFrame = false;
        bool m_subsurfaceEnabled = true;
        float m_subsurfaceMaxRadius = 0.012f;
        bool m_subsurfaceTransmission = true;
        bool m_subsurfaceActiveThisFrame = false;
        SsaoStabilitySettings m_ssaoStability;
        // Temporal history: which of the two targets this frame writes, whether the other one holds a
        // usable previous frame, and the camera it was rendered with.
        uint32_t m_ssaoTemporalWriteIndex = 0;
        uint32_t m_ssaoTemporalFrame = 0;
        bool m_ssaoTemporalHistoryValid = false;
        bool m_ssaoTemporalActiveThisFrame = false;
        // GTAO writes its bent normal into the SSAO targets this frame and DeferredLighting reads it (H4c).
        bool m_runtimeAoBentNormalActiveThisFrame = false;
        float m_ssaoPrevCameraPV[16]{};
        float m_ssaoPrevCameraPos[3]{};
        ClusterDrawStats m_lastClusterDrawStats{};
        ClusterDrawStats m_lastClusterShadowStats{};
        DebugVisualizationSystem m_debugVisualization;
        FluidHeightfieldSim m_fluidSim;
        WaterFogSheet       m_waterFogSheet;
        WindHazeField       m_windHaze;
        SmokeVolumeSim m_smokeSim;
        DynamicWindSources m_dynamicWind;
        VoxelWindFieldBinding m_voxelWind;
        std::unique_ptr<Fluid::GpuIsoSurfaceExtractor> m_smokeSurfaceGpu;
        ParticleSystem m_particleSystem;
        OceanSurfaceHeightField m_oceanSurfaceHeights;
        Crowd::CrowdSystem m_crowdSystem;

        SrvDescriptorAllocator m_srvAllocator;
        BloomRenderer m_bloomRenderer;
        AutoExposure m_autoExposure;
        ClusterGpuCulling m_clusterGpuCulling;
        ClusterVertexRaster m_clusterVertexRaster; // render.vgraster cpu|compute
        ClusterInstanceBuffer m_clusterInstanceBuffer;
        ClusterMaterialTable m_clusterMaterialTable;
        ClusterStreamingFeedback m_clusterStreamingFeedback;
        ClusterFeedbackReadout m_clusterFeedbackScratch;
        ClusterHzb m_clusterHzb[ClusterGpuCulling::kMaxViews];   // VG-a: one main-view HZB per frame view
        ClusterOcclusionStats m_clusterOcclusionStats;
        // VG-a shadow: one HZB per (frame view, cascade); slots 0..3 of ClusterGpuCulling are the cascades.
        ClusterHzb m_clusterShadowHzb[ClusterGpuCulling::kMaxViews][ClusterGpuCulling::kMainViewSlot];
        ClusterOcclusionStats m_clusterShadowOcclusionStats[ClusterGpuCulling::kMainViewSlot];
        ClusterResidencyManager m_clusterResidency;
        ClusterPagePool m_clusterPagePool;
        // Owns the once-per-frame sequencing of the four above (instance refresh, residency
        // sizing, page-pool upload, feedback frame) and the state that sequencing needs -- the
        // offset-table VA every GPU-driven view binds, and the frame/group counters that make
        // the step idempotent. See RendererClusterFrame.cpp for where it is driven from.
        ClusterFrameUpdate m_clusterFrameUpdate;
        GpuDescriptorHandle m_nullTextureSrv{};
        Texture* m_defaultAlbedoTexture     = nullptr;
        Texture* m_defaultOcclusionTexture  = nullptr;
        Texture* m_defaultNormalTexture     = nullptr;
        Texture* m_defaultEmissiveTexture   = nullptr; // white: emissive = material factor alone
        Texture* m_toonFaceShadowMap        = nullptr; // SDF face-shadow threshold map (t19), optional
        std::vector<std::unique_ptr<Texture>> m_defaultTextures; // owns default albedo/AO fallbacks
        Viewport m_viewport{};
        Rect m_scissorRect{};
        bool m_comInitialized = false;

        CameraState m_cameraState;

        RenderTargetPool m_renderTargetPool;
        
        // Debug screenshot state. m_screenshotRequested means "record a copy this frame";
        // m_screenshotCopyRecorded means "a copy is in the submitted command list and the
        // PNG still has to be written". Both are main-thread only.
        TextureCapture m_textureCapture;
        std::wstring      m_screenshotPath;
        std::string       m_screenshotResult;
        // Name of the capture target to resolve at record time (e.g. "backbuffer", "shadow0",
        // "gbuffer.albedo"). Resolving eagerly and holding a resource pointer would go stale
        // across a resize.
        std::string       m_captureTargetName;
        bool              m_screenshotRequested    = false;
        bool              m_screenshotCopyRecorded = false;
        bool              m_screenshotResultReady  = false;

        // Per-pass GPU timing. The counter is monotonic (the swap-chain back-buffer index
        // is not: it wraps every GetBackBufferCount() frames, which would alias distinct
        // frames onto the same profiler ring slot).
        GpuTimestampProfiler m_gpuTimestampProfiler;
        uint64_t             m_gpuProfilerFrameCounter = 0;
        // Render() calls on every backend (m_gpuProfilerFrameCounter counts DX12 frames only). Tells the dynamic
        // vertex rings which writes belong to the same frame.
        uint64_t             m_renderCallCounter = 0;

        std::vector<DeferredUploadBatch> m_deferredUploadBatches;
        // Filled by EnvironmentManager::EnsureTexturesUploaded during this frame's recording; see
        // RetireFrameEnvironmentUploads. Before, Skybox / IblSystem kept these upload heaps forever.
        std::vector<Resource> m_frameEnvironmentUploads;
        // Scene, SWRT / DXR tracers, SWRTExecutor and their stats. m_gi bakes against it, so it comes first.
        RayTracingSystem m_rayTracing;
        // Irradiance probe grid with its bake, and the surface cache.
        GlobalIlluminationSystem m_gi;
        SceneSubmitter m_sceneSubmitter;

        RenderFeatureSettings m_settings;
        bool m_sceneColorHistoryValid = false;
        // SWRT reflection texture readable for this frame, decided once in
        // BuildRenderPassExecutionPolicy (lighting reflectionMode) and reused by the composite.
        bool m_swrtReflectionReadable = false;
        // ReSTIR lighting texture readable for this frame (same snapshot rule): drives the LightCB
        // bit 8 and the t23 SRV of DeferredLighting.
        bool m_swrtReSTIRLightingReadable = false;
        bool m_swrtReSTIRGIReadable = false;
        // Whether the swap chain is *actually* running HDR10 right now, as decided by the last
        // Renderer::ResizeViewport call (m_settings.enableHdrOutput alone can lag this by one
        // resize -- see the comment there). ToneMapSceneColor reads this, not the raw setting, so
        // the tone-map shader's encode path always matches the backbuffer's real format.
        bool m_hdrOutputActive = false;
        ViewOutputTarget m_viewOutputs[2];
        UINT m_viewOutputSlots = 1;
        UINT m_viewOutputSlot = 0;
        UINT m_windowWidth = 0;
        UINT m_windowHeight = 0;
        bool m_viewOutputEnabled = false;
        bool m_skipShadowCasters = false;
        bool m_shadowAlphaMask = true;
        float m_deltaTime = 0.0f;
        float m_sceneTime = 0.0f;
        GraphicsRuntime m_graphicsRuntime = GetBuildDefaultGraphicsRuntime();
        IRhiFrameOverlay* m_frameOverlay = nullptr;
        std::array<FrameComputeHook, static_cast<size_t>(FrameComputeHookSlot::Count)> m_frameComputeHooks;
        // Last logged camera signature, so the view-projection is reported when it changes rather
        // than every frame.
        std::string m_lastLoggedCameraSignature;
        BackendFeatureSupport m_featureSupport{};
        RenderPassRegistry m_passRegistry;

        // Async compute resources (created in Initialize; null if compute queue unavailable)
        std::vector<CommandAllocator> m_computeAllocators; // per frame-buffer
        CommandList                   m_computeCmdList;
        bool                          m_computeCmdListReady = false;
        ComPtr<ID3D12Fence>           m_crossQueueFence;
        UINT64                        m_crossQueueFenceVal  = 0;

        // Per frame-buffer slot: fence value the compute queue was signaled with
        // after that slot's compute command list was last submitted (0 if that
        // slot's allocator/command list have never been used). Reuses
        // m_crossQueueFence's timeline. Waited on by WaitForComputeFrameFence()
        // before Reset()-ing the slot on a later frame, so the reset is safe even
        // though RendererFrameCoordinator's graphics-only frame fence never waits
        // on compute queue work.
        std::vector<UINT64> m_computeFrameFenceValues;
        HANDLE               m_computeFrameFenceEvent = nullptr;

        // Extra graphics command list slots opened when a Node ends at a genuine
        // cross-queue join (RenderGraph::Execute's submitCurrentGraphicsNode /
        // acquireNextGraphicsNode). One vector per frame-buffer slot; grows on
        // demand as additional joins occur within a single frame. Reuse across
        // frames is safe under the same guarantee as the primary per-frame command
        // list: RendererFrameCoordinator::BeginFrame waits for that frame-buffer
        // slot's frame fence (signaled only after all of that frame's graphics
        // work, including every Node command list, has been submitted) before any
        // of the slot's allocators are reset again.
        struct GraphicsNodeCommandList
        {
            CommandAllocator allocator;
            CommandList      cmdList;
        };
        std::vector<std::vector<GraphicsNodeCommandList>> m_graphicsNodeCommandLists; // [frame-buffer][node slot]

        // Composed subsystems  Emust be declared after all members they reference.
        // Held by pointer so Renderer.h does not pull in their headers (B-2b-2); never null after construction.
        std::unique_ptr<SceneSynchronizer> m_sceneSynchronizer;
        std::unique_ptr<EnvironmentManager> m_environmentManager;
    };
}

namespace SasamiEngine::inline Renderer { using namespace Runtime; }
