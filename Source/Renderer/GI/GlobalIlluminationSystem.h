#pragma once

#include "Renderer/Graphics/GIBakeStatus.h"
#include "Renderer/GI/IrradianceProbeGrid.h"
#include "Renderer/RayTracing/RayTracingSystem.h"

#include <cstdint>
#include <memory>
#include <string>

namespace SasamiEngine::inline Renderer
{
    namespace SurfaceCache
    {
        struct SurfaceCacheScene;
        struct SurfaceCacheSunSettings;
        struct SurfaceCacheBvhAddresses;
        class GpuSurfaceCacheSunLighter;
    }
    namespace Lightmap
    {
        struct LightmapScene;
    }

    // GI baked by tracing against the SWRT BVH of a RayTracingSystem: the irradiance probe grid with its bake
    // state machine, status log and on-disk cache (GlobalIlluminationSystem.cpp), and the surface cache whose
    // sun light is traced per card texel (GlobalIlluminationSurfaceCache.cpp). Both run only when asked; the
    // frame tail steps them once per frame (StepBake / StepSurfaceCacheBvh) and does nothing unless a request
    // is pending.
    class GlobalIlluminationSystem
    {
    public:
        using GIBakeState = Renderer::Graphics::GIBakeState;
        using GIBakeStatus = Renderer::Graphics::GIBakeStatus;

        // Renderer state the bake step reads each frame.
        struct BakeStepInputs
        {
            bool giReady = false;              // RendererReadyState::giReady
            bool swrtReady = false;            // RendererReadyState::swrtReady
            float skyRadianceScale = 1.0f;     // RenderFeatureSettings::giSkyRadianceScale
            uint32_t punctualLightFalloff = 0; // RenderFeatureSettings::punctualLightFalloff
        };

        explicit GlobalIlluminationSystem(RayTracingSystem& rayTracing);
        ~GlobalIlluminationSystem();
        GlobalIlluminationSystem(const GlobalIlluminationSystem&) = delete;
        GlobalIlluminationSystem& operator=(const GlobalIlluminationSystem&) = delete;

        IrradianceProbeGrid& ProbeGrid() { return m_probeGrid; }
        const IrradianceProbeGrid& ProbeGrid() const { return m_probeGrid; }

        // Probe bake control (works in all render modes including Raster).
        void RequestBake();
        void ResetAndRebake();
        void CancelBake();
        bool IsBakeRequested() const { return m_bakeRequested; }
        GIBakeStatus GetBakeStatus() const;
        // Continuous mode: once a full pass over the probe grid completes, immediately
        // restart it instead of stopping, so probes keep tracking scene changes (DDGI-style).
        void SetContinuousMode(bool enabled) { m_continuousMode = enabled; }
        bool GetContinuousMode() const { return m_continuousMode; }
        // Multi-bounce (DDGI sec. 4): a one-shot bake runs `passes` full passes, each adding one
        // bounce read from the previous pass; gain weights that bounce term (0 = single bounce).
        // Takes effect on the next bake.
        void SetBounce(uint32_t passes, float gain) { m_bouncePasses = passes < 1u ? 1u : passes; m_bounceGain = gain < 0.0f ? 0.0f : gain; }
        uint32_t GetBouncePasses() const { return m_bouncePasses; }
        float GetBounceGain() const { return m_bounceGain; }
        uint32_t GetBakePass() const { return m_bakePass; }
        // Probe relocation (GI_RelocateProbe): a new one-shot bake first runs this many full passes that
        // only move probes out of geometry. 0 = off (the bake puts every probe back on its grid point).
        // Takes effect on the next bake.
        void SetRelocationPasses(uint32_t passes) { m_relocationPasses = passes; }
        uint32_t GetRelocationPasses() const { return m_relocationPasses; }
        // Probe-ray back-face hits: 0 = reject (DDGI), 1 = shade with the flipped normal,
        // 2 = debug, bake each probe's miss / front / back-face ray shares instead of radiance.
        void SetBackfaceMode(uint32_t mode) { m_backfaceMode = mode > 2u ? 0u : mode; }
        uint32_t GetBackfaceMode() const { return m_backfaceMode; }

        // device may be null (before the renderer initialized); every call below then returns false or
        // only updates the CPU side, as the renderer did before.
        bool SaveProbeCache(IRHIDevice* device, const std::string& path, uint64_t stateHash);
        bool LoadProbeCache(IRHIDevice* device, const std::string& path, uint64_t stateHash);
        void FitProbeGridToScene(IRHIDevice* device,
                                 float bMinX, float bMinY, float bMinZ,
                                 float bMaxX, float bMaxY, float bMaxZ,
                                 float margin);
        // World AABB over every ray-tracing scene instance. False (outputs untouched) while there are none.
        bool GetSceneWorldBounds(float outMin[3], float outMax[3]) const;
        bool FitProbeGridToSceneAuto(IRHIDevice* device, float margin, std::uint32_t probeBudget);
        float SetProbeGridSpacing(IRHIDevice* device, float targetSpacing, std::uint32_t probeBudget);
        float SetProbeGridSpacingInBox(IRHIDevice* device, float targetSpacing, const float boxMin[3],
                                       const float boxMax[3], float margin, std::uint32_t probeBudget);
        // Sparse probes (todo111): store only the grid points within one cell of a ray-tracing scene
        // triangle. Applied at the next grid fit; setting it rebuilds the layout now and rebakes.
        void SetSparseProbes(IRHIDevice* device, bool enabled);
        bool GetSparseProbes() const { return m_sparseProbes; }

        // Advances a requested probe bake by one frame: the two waiting states (probe grid, SWRT BVH), the
        // SWRT BVH update the probe rays trace against, the probe dispatch, the progress logging and the
        // continuous-mode restart. A no-op unless a bake is requested.
        void StepBake(const BakeStepInputs& inputs, const LightSystem& lights, IRHIDevice* device, CommandList* cmdList);

        // Surface cache S2. The `surfacecache` command builds the mesh cards on a thread and hands them
        // over. LightSurfaceCacheSun traces one SWRT shadow ray per card texel toward the current sun
        // (one-shot submit + wait) into scene->sun. While the SWRT BVH does not exist yet it asks the frame
        // tail to build it (StepSurfaceCacheBvh) and returns false with `outPending` set.
        void SetSurfaceCacheScene(std::shared_ptr<SurfaceCache::SurfaceCacheScene> scene);
        std::shared_ptr<SurfaceCache::SurfaceCacheScene> GetSurfaceCacheScene() const { return m_surfaceCacheScene; }
        bool LightSurfaceCacheSun(const SurfaceCache::SurfaceCacheSunSettings& settings, const LightSystem& lights,
                                  IRHIDevice* device, bool& outPending, std::string& outError);
        void StepSurfaceCacheBvh(bool swrtReady, IRHIDevice* device, CommandList* cmdList);

        // Lightmap L2: the surface cache sun light on the lightmap UV2 texels instead of the mesh cards.
        // Same rays, BVH request and pending rule as LightSurfaceCacheSun; the result goes to scene->sun.
        void SetLightmapScene(std::shared_ptr<Lightmap::LightmapScene> scene);
        std::shared_ptr<Lightmap::LightmapScene> GetLightmapScene() const { return m_lightmapScene; }
        bool BakeLightmapSun(const SurfaceCache::SurfaceCacheSunSettings& settings, const LightSystem& lights,
                             IRHIDevice* device, bool& outPending, std::string& outError);

    private:
        // Shared start of both sun bakes: the SWRT BVH (requests it and sets outPending while missing),
        // the initialized shadow-ray lighter and the unit direction toward the current sun.
        bool BeginSunTrace(const LightSystem& lights, IRHIDevice* device, SurfaceCache::SurfaceCacheBvhAddresses& outBvh,
                           float outToSun[3], bool& outPending, std::string& outError);
        void RefreshBakeStatus(GIBakeState state, uint32_t bvhMissingMask = 0u);
        void SetBakePhase(const char* phase);
        void AddBakeLog(const char* phase, const char* format, ...);
        // Rebuilds the probe mask for the current grid (dense when sparse probes are off) and gives the
        // grid a fresh zeroed buffer. Only at the fit / toggle points: never mid-bake.
        void ReallocProbeLayout(IRHIDevice* device);

        RayTracingSystem& m_rayTracing;

        IrradianceProbeGrid m_probeGrid;
        bool     m_bakeRequested    = false;
        bool     m_continuousMode   = false;
        bool     m_bakeClearPending = false;
        bool     m_sparseProbes     = true;
        uint32_t m_bakeFrameIndex   = 0u; // bake dispatches so far (logs, first-dispatch check); not the jitter seed
        uint32_t m_bakeJitterPass   = 0u; // ray jitter seed: advances per finished pass, not per dispatch
        uint32_t m_bouncePasses     = 4u;
        float    m_bounceGain       = 1.0f;
        uint32_t m_backfaceMode     = 0u;
        uint32_t m_bakePass         = 0u; // full passes finished by the current one-shot bake
        uint32_t m_relocationPasses = 2u;
        uint32_t m_relocatePass     = 0u; // relocation passes finished by the current bake
        uint32_t m_bakeRelocationPasses = 2u; // m_relocationPasses taken when the current bake was requested
        GIBakeStatus m_bakeStatus{};
        uint32_t m_bakeLogSequence = 0u;
        uint32_t m_lastLoggedMissingMask = 0xFFFFFFFFu;
        uint32_t m_lastLoggedCompletedProbes = 0xFFFFFFFFu;

        std::shared_ptr<SurfaceCache::SurfaceCacheScene> m_surfaceCacheScene;
        std::unique_ptr<SurfaceCache::GpuSurfaceCacheSunLighter> m_surfaceCacheSunLighter;
        bool m_surfaceCacheBvhRequested = false; // also set by BakeLightmapSun
        std::shared_ptr<Lightmap::LightmapScene> m_lightmapScene;
    };
}
