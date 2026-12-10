#pragma once
#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Settings/RenderSettings.h"
#include "Renderer/Config/RayTracingStats.h"
#include "Renderer/RayTracing/RayTracingScene.h"
#include "Renderer/RayTracing/SwrtAoDenoiser.h"
#include "Renderer/Scene/LightSystem.h"
#include <cstdint>
#include <limits>

namespace SasamiEngine::inline Renderer
{
    namespace Resources { class RenderTargetPool; }
    using Resources::RenderTargetPool;
    class GpuSoftwareRayTracer;
    class DxrRayTracer;
    namespace Scene { class Skybox; }
    using Scene::Skybox;
    class IrradianceProbeGrid;

    // Executes software (GPU compute) and hardware ray tracing passes.
    // Owns per-frame caching state (partial update intervals, scene version tracking).
    class SWRTExecutor
    {
    public:
        // Quality/update settings resolved from the current performance preset.
        struct PartialBehavior
        {
            uint32_t shadowMapSize           = 4096u;
            uint32_t shadowUpdateInterval    = 1u;
            float    reflectionResolutionScale = 1.0f;
            uint32_t reflectionUpdateInterval  = 2u;
            uint32_t reflectionPhaseCount      = 2u;
            float    reflectionMaxRoughness    = 0.65f;
            float    reflectionMinEnergy       = 0.005f;
            float    reflectionMaxHitDistance  = 35.0f;
            float    reflectionMaxTraceDistance = 60.0f;
        };

        struct InitParams
        {
            IRHIDevice*          device                = nullptr;
            RenderTargetPool*    renderTargetPool      = nullptr;
            GpuSoftwareRayTracer* gpuSoftwareRayTracer = nullptr;
            DxrRayTracer*        dxrRayTracer          = nullptr;
            RayTracingScene*     rayTracingScene       = nullptr;
            LightSystem*         lightSystem           = nullptr;
            Skybox*              skybox                = nullptr;
            IrradianceProbeGrid* probeGrid             = nullptr;
            DescriptorHeap*      srvHeap               = nullptr;
        };

        // Per-frame camera/viewport data shared across execute calls.
        struct FrameContext
        {
            float cameraPos[3]   = {};
            float cameraInvPV[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
            float viewportWidth  = 0.0f;
            float viewportHeight = 0.0f;
            float deltaTime      = 0.0f;
        };

        void Initialize(const InitParams& params);

        // Resolve quality settings for the given preset.
        PartialBehavior ResolveBehavior(RayTracingPerformancePreset preset) const;

        // Accessors for cache state needed by Renderer's pre-pass setup.
        uint32_t GetReflectionPhaseIndex() const { return m_cache.reflectionPhaseIndex; }
        bool IsShadowCacheValid() const { return m_cache.shadowValid; }
        bool IsReflectionCacheValid() const { return m_cache.reflectionValid; }
        // True once a trace has written the SWRT reflection texture at its current allocation.
        // Unlike reflectionValid it survives InvalidateCache (scene edits): the old result stays
        // readable until the retrace lands, so the lighting and the composite agree on it.
        bool IsReflectionTextureWritten() const { return m_cache.reflectionWritten; }
        // True once the SWRT AO texture holds a traced result (false until the async BVH
        // build has published and an AO dispatch succeeded at the current size).
        bool IsAmbientOcclusionValid() const { return m_cache.aoValid; }
        // True once ExecuteReSTIRLighting has written the ReSTIR lighting texture at its current size.
        bool IsReSTIRLightingWritten() const { return m_cache.restirLightingWritten; }
        // True once ExecuteReSTIRGI has written the ReSTIR GI texture at its current size.
        bool IsReSTIRGIWritten() const { return m_cache.restirGIWritten; }

        // Invalidate from outside (e.g. after scene clear).
        void InvalidateCache();

        // Notify that shadow/reflection GPU resources were reallocated (cache is stale).
        void OnShadowResourcesReallocated()   { m_cache.shadowValid     = false; }
        void OnReflectionResourcesReallocated(){ m_cache.reflectionValid = false; }
        // The reflection texture itself was (re)created: its contents are undefined until the next trace.
        void OnReflectionTextureReallocated()
        {
            m_cache.reflectionValid   = false;
            m_cache.reflectionWritten = false;
        }
        // The AO texture was (re)created: its contents are undefined until the next AO dispatch.
        void OnAmbientOcclusionTextureReallocated() { m_cache.aoValid = false; }
        // The ReSTIR lighting texture was (re)created or skipped: do not read it until rewritten.
        void OnReSTIRLightingTextureReallocated() { m_cache.restirLightingWritten = false; }
        // Same for the ReSTIR GI texture; the next run also starts without temporal history.
        void OnReSTIRGITextureReallocated() { m_cache.restirGIWritten = false; }
        void InvalidateShadowCache()          { m_cache.shadowValid     = false; }

        // Execute software directional shadow (GPU BVH).
        bool ExecuteDirectionalShadow(CommandList* cmdList,
                                      const LightSystem::ShadowPassContext& shadowContext,
                                      const FrameContext& ctx,
                                      const PartialBehavior& behavior,
                                      const RenderSettings& settings,
                                      RayTracingStats& outStats);

        // Execute software reflections (GPU BVH), including optional GI probe update.
        bool ExecuteReflections(CommandList* cmdList,
                                const FrameContext& ctx,
                                const PartialBehavior& behavior,
                                const RenderSettings& settings,
                                RayTracingStats& outStats);

        bool ExecuteAmbientOcclusion(CommandList* cmdList,
                                     const FrameContext& ctx,
                                     const RenderSettings& settings,
                                     RayTracingStats& outStats);

        // ReSTIR DI light pick + shadow ray per pixel on the raster GBuffer (SWRT_Shadow_ReSTIR_CS),
        // read by the deferred lighting pass. Runs before Lighting. DX12 only.
        bool ExecuteReSTIRLighting(CommandList* cmdList,
                                   const FrameContext& ctx,
                                   const RenderSettings& settings,
                                   RayTracingStats& outStats);

        // ReSTIR GI indirect diffuse on the raster GBuffer (SWRT_ReSTIR_GI_CS), read by the deferred
        // lighting pass in place of the probe / sky ambient diffuse. Runs before Lighting. DX12 only.
        bool ExecuteReSTIRGI(CommandList* cmdList,
                             const FrameContext& ctx,
                             const RenderSettings& settings,
                             RayTracingStats& outStats);

        // Execute hardware DXR ray tracing.
        bool ExecuteHardware(CommandList* cmdList,
                             UINT backIndex,
                             const FrameContext& ctx,
                             RenderSettings& settings,   // mutable: updates hardwareRayTracingResolutionScale
                             RayTracingStats& outStats);

        bool IsHardwareSupported() const;

    private:
        struct CacheState
        {
            bool     shadowValid                      = false;
            bool     reflectionValid                  = false;
            bool     reflectionWritten                = false;
            bool     aoValid                          = false;
            bool     restirLightingWritten            = false;
            bool     restirGIWritten                  = false;
            uint32_t framesSinceShadowUpdate         = 0u;
            uint32_t framesSinceReflectionUpdate      = 0u;
            uint32_t reflectionPhaseIndex             = 0u;
            uint32_t reflectionPendingPhasePasses     = 0u;
            uint32_t shadowMapSize                    = 0u;
            uint32_t reflectionWidth                  = 0u;
            uint32_t reflectionHeight                 = 0u;
            uint64_t shadowSceneVersion               = 0u;
            uint64_t reflectionSceneVersion           = 0u;
            uint64_t shadowLightHash                  = 0u;
            float    shadowLightViewProjection[16]    = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
            uint64_t reflectionLightingHash           = 0u;
            float    reflectionCameraPosition[3]      = {};
            float    reflectionInverseViewProjection[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
        };

        uint64_t ComputeSceneVersion() const;
        uint64_t ComputeShadowLightHash() const;
        uint64_t ComputeReflectionLightingHash(const RenderSettings& settings) const;
        bool HasShadowProjectionChanged(const float lightViewProjection[16]) const;
        bool HasReflectionCameraChanged(const float cameraPos[3], const float cameraInvPV[16]) const;

        void ConfigureFrameDesc(RayTracingFrameDesc& frameDesc,
                                RayTracingRuntimeStats& outRuntimeStats,
                                const FrameContext& ctx,
                                RenderSettings& settings) const;

        bool ExecuteHardwareImpl(CommandList* cmdList,
                                 UINT backIndex,
                                 const RayTracingFrameDesc& frameDesc,
                                 RayTracingRuntimeStats& outStats);

        IRHIDevice*          m_device              = nullptr;
        RenderTargetPool*    m_renderTargetPool     = nullptr;
        GpuSoftwareRayTracer* m_gpuSoftwareRayTracer = nullptr;
        DxrRayTracer*        m_dxrRayTracer         = nullptr;
        RayTracingScene*     m_rayTracingScene      = nullptr;
        LightSystem*         m_lightSystem          = nullptr;
        Skybox*              m_skybox               = nullptr;
        IrradianceProbeGrid* m_probeGrid            = nullptr;
        DescriptorHeap*      m_srvHeap              = nullptr;

        CacheState m_cache{};
        uint32_t   m_giFrameIndex = 0u;
        uint32_t   m_aoFrameIndex = 0u;
        SwrtAoDenoiser m_aoDenoiser;
    };
}
