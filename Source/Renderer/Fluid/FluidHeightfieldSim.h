#pragma once

#include "Renderer/Graphics/FluidSettings.h"

#include "Renderer/Fluid/DynamicWindSources.h"
#include "Renderer/RHI/GraphicsDevice.h"

#include <cstdint>
#include <string>
#include <wrl.h>

namespace SasamiEngine::Renderer
{
    // =========================================================================
    // FluidHeightfieldSim
    //
    // GPU heightfield / shallow-water ripple simulation using the discrete 2D
    // wave equation (Muller & Fischer, GDC 2008, "Fast Water Simulation for
    // Games Using Height Fields"):
    //
    //   force    = waveSpeedSq * (sum of 4 neighbor heights - 4 * center height) / cellSize^2
    //   velocity += force * dt
    //   velocity *= damping
    //   height   += velocity * dt
    //
    // Symplectic Euler is stable only while the Courant number waveSpeed * dt / cellSize
    // stays under ~0.708, so Update() splits a frame into PlanSubsteps().count dispatches
    // that keep it at or below MAX_COURANT (0.5). damping is the amplitude kept per
    // 1/60 s (DAMPING_REFERENCE_RATE), applied as damping^(subDt * 60) per substep, so
    // the decay no longer depends on the frame rate (at 60 fps it equals the old factor).
    //
    // A ping-pong pair of GPU buffers holds (height, velocity) per grid cell.
    // Each Update() dispatch reads one buffer and writes the other, then flips
    // which buffer is considered "current" for rendering. Grid edges use
    // clamped (Neumann-style) neighbor sampling, implemented in the compute
    // shader — no data-dependent branching is needed on the C++ side.
    //
    // Integration: GetCurrentHeightGpuVA() -> bind as an inline SRV (t0) in
    // FluidSurface_VS for per-vertex height displacement.
    // =========================================================================
    class FluidHeightfieldSim
    {
    public:
        // Mirrors FluidUpdateCB (b0) in FluidHeightfield_CS.hlsl byte-for-byte.
        struct alignas(256) FluidUpdateCBData
        {
            float    originX = 0.0f;
            float    originZ = 0.0f;
            float    cellSize = 0.25f;
            float    invCellSizeSq = 16.0f;   // 1 / cellSize^2, precomputed for the shader
            uint32_t countX = 0u;
            uint32_t countZ = 0u;
            float    waveSpeedSq = 16.0f;
            float    damping = 0.995f;
            float    dt = 0.0f;
            uint32_t splashActive = 0u;       // 0 or 1
            float    splashX = 0.0f;
            float    splashZ = 0.0f;
            float    splashRadius = 0.5f;
            float    splashStrength = 1.0f;
            float    surfaceHeight = 0.0f;    // world-space Y offset of the rest surface; read by FluidSurface_VS
            float    pad1 = 0.0f;
        };
        static_assert(sizeof(FluidUpdateCBData) == 256u);

        // b1, right after FluidUpdateCBData in the same upload buffer: what drives the surface current.
        // currentScale == 0 and currentReset == 0 leave the shader on the old path.
        struct alignas(256) WaterCurrentCBData
        {
            uint32_t windCount = 0u;
            float    currentScale = 0.0f;   // WIND_DRIFT_FACTOR * gain, 0 = current off
            float    currentRelax = 0.0f;   // 1 - exp(-dt / tau) for this step
            uint32_t currentReset = 0u;     // 1 = zero the current buffer first (after (re)allocation)
            float    ambientWind[4] = {0.0f, 0.0f, 0.0f, 0.0f}; // xyz m/s
            DynamicWindSourceGpu sources[DynamicWindSources::MAX_SOURCES];
            // Wind pressure on the surface (WindWaveSettings): equivalent height = pressureScale * p,
            // pressureScale = gain / (rho_water g); 0 = off (old path).
            float    pressureScale = 0.0f;
            float    gustCoefficient = 0.0f; // turbulent pressure = gust * rho_air |w_xz|^2 * noise
            float    time = 0.0f;            // seconds, drives the gust noise
            float    pad = 0.0f;
        };
        static_assert(sizeof(WaterCurrentCBData) == 512u);

        // Wind pushing on the surface. Air pressure enters the shallow-water wave equation as an
        // equivalent height p / (rho_w g) (inverse barometer; d2h/dt2 = c^2 lap(h + p/(rho_w g))):
        //  - normal (stagnation) pressure 0.5 rho_a max(-w_y, 0)^2 of wind blowing down onto the water,
        //  - turbulent pressure fluctuations gust * rho_a |w_xz|^2 * noise of horizontal wind, the
        //    seed of wind waves in Phillips (1957); the noise is carried downwind by a flow map
        //    (Vlachos 2010). gust (real rms ~0.005-0.01) and gain are look values for a small pool.
        // No Miles/Jeffreys growth feedback (forcing only, so it cannot make the step unstable).
        static constexpr float AIR_DENSITY = 1.225f;
        static constexpr float WATER_DENSITY = 1000.0f;
        using WindWaveSettings = Renderer::Graphics::FluidWindWaveSettings;

        // Wind-driven surface drift: about 3% of the 10 m wind (Keulegan 1951; Wu 1983 field data
        // 2.8-3.5%). `gain` exaggerates it for a small pool; tau is how fast the water follows.
        static constexpr float WIND_DRIFT_FACTOR = 0.03f;
        using CurrentSettings = Renderer::Graphics::FluidCurrentSettings;

        struct SplashDesc
        {
            float worldX = 0.0f;
            float worldZ = 0.0f;
            float radius = 0.5f;
            float strength = 1.0f;
        };

        FluidHeightfieldSim();
        ~FluidHeightfieldSim();

        FluidHeightfieldSim(const FluidHeightfieldSim&) = delete;
        FluidHeightfieldSim& operator=(const FluidHeightfieldSim&) = delete;

        // Call once at startup.
        bool Initialize(IRHIDevice& device);

        // Configure grid extents. Safe to call before Initialize(); triggers a
        // buffer reallocation (state reset to flat/at-rest) on the next Update().
        void SetGridOrigin(float x, float z) { m_originX = x; m_originZ = z; }
        void SetCellSize(float s);
        void SetGridCount(uint32_t cx, uint32_t cz);
        void FitToSceneBounds(float bMinX, float bMinZ, float bMaxX, float bMaxZ, float margin = 1.0f);

        float GetSurfaceHeight() const { return m_surfaceHeight; }
        void  SetSurfaceHeight(float y) { m_surfaceHeight = y; }
        float GetWaveSpeed() const { return m_waveSpeed; }
        void  SetWaveSpeed(float v) { m_waveSpeed = (v > 0.0f) ? v : 1.0f; }
        // Amplitude kept per 1/60 s (DAMPING_REFERENCE_RATE), not per Update() call.
        float GetDamping() const { return m_damping; }
        void  SetDamping(float d) { m_damping = (d >= 0.0f && d <= 1.0f) ? d : 0.995f; }
        bool  GetEnabled() const { return m_enabled; }
        void  SetEnabled(bool e) { m_enabled = e; }

        // Injects a single splash impulse at the given world-space XZ, consumed
        // by (and cleared after) the next Update() call.
        void InjectSplash(const SplashDesc& splash) { m_pendingSplash = splash; m_hasPendingSplash = true; }

        const CurrentSettings& GetCurrentSettings() const { return m_currentSettings; }
        void SetCurrentSettings(const CurrentSettings& settings);
        // Wind for the next Update: the run-time sources plus a uniform ambient wind (m/s).
        void SetWind(const DynamicWindSources& winds, const float ambientWind[3]);
        // CPU twin of the shader's target current at a surface point (xz, m/s):
        // scale * (ambient + sum of Kernel * Envelope * velocity).
        static void TargetCurrent(const DynamicWindSources& winds, const float ambientWind[3], float scale,
                                  const float position[3], float outCurrent[2]);
        float GetCurrentScale() const;
        const WindWaveSettings& GetWindWaveSettings() const { return m_windWaveSettings; }
        void SetWindWaveSettings(const WindWaveSettings& settings);
        // CPU twin of the shader's mean (noise-free) equivalent height of the wind pressure at a
        // surface point, in metres (negative = pushed down). Gusts are left out.
        static float WindPressureHeight(const DynamicWindSources& winds, const float ambientWind[3],
                                        const WindWaveSettings& settings, const float position[3]);

        // Reallocates the ping-pong buffers if the grid cell count changed since the
        // last allocation. Must be called before the render graph records any reads
        // of GetCurrentHeightGpuVA()/GetUpdateCBGpuVA() into the frame's command list
        // (i.e. before RegisterPassesToRenderGraph/Execute), so a reallocation never
        // destroys a buffer already referenced by an open, unexecuted command list.
        // No-op (returns true) if disabled, uninitialized, or capacity already matches.
        bool PrepareFrame(IRHIDevice& device);

        static constexpr float    MAX_COURANT = 0.5f;
        static constexpr uint32_t MAX_SUBSTEPS = 16u;
        static constexpr float    DAMPING_REFERENCE_RATE = 60.0f; // damping = amplitude kept per 1/60 s

        struct SubstepPlan
        {
            uint32_t count = 1u;
            float    subDt = 0.0f;
            float    simulatedDt = 0.0f;  // count * subDt; less than dt when MAX_SUBSTEPS capped it
            float    stepDamping = 1.0f;  // damping^(subDt * DAMPING_REFERENCE_RATE)
        };
        // Smallest substep count with waveSpeed * subDt / cellSize <= MAX_COURANT. Past MAX_SUBSTEPS
        // the frame is shortened instead (simulatedDt < dt), so a long hitch never diverges.
        static SubstepPlan PlanSubsteps(float dt, float waveSpeed, float cellSize, float damping);

        // Dispatches the wave-equation compute update PlanSubsteps().count times, advancing the
        // sim by dt (or less after a long hitch). No-op (returns true) if disabled or the
        // pipeline failed to compile.
        bool Update(float dt, IRHIDevice& device, CommandList& cmdList);

        // What the last Update() that dispatched did, plus counts since startup (fluid.water status).
        struct SubstepStats
        {
            uint32_t lastSubsteps = 0u;
            float    lastDt = 0.0f;
            float    lastSubDt = 0.0f;
            float    lastSimulatedDt = 0.0f;
            float    lastTruncatedSec = 0.0f;   // dt - simulatedDt of the last update (0 unless capped)
            uint64_t updates = 0u;
            uint64_t capHits = 0u;              // updates that MAX_SUBSTEPS shortened
            double   totalTruncatedSec = 0.0;
            uint32_t maxSubsteps = 0u;          // largest count seen since startup
        };
        const SubstepStats& GetSubstepStats() const { return m_substepStats; }

        // GPU VA of the buffer holding the latest simulated state. Valid after
        // Initialize(); reads as flat/zero before the first Update().
        D3D12_GPU_VIRTUAL_ADDRESS GetCurrentHeightGpuVA() const;

        // GPU VA of the update CB (FluidUpdateCBData), refreshed once per Update() call.
        // FluidSurfaceRenderPass binds this directly (b1) for grid-info fields (origin,
        // cellSize, countX/Z, surfaceHeight) instead of owning a duplicate CB — the pass
        // reads it with a 1-frame lag, same as GetCurrentHeightGpuVA().
        D3D12_GPU_VIRTUAL_ADDRESS GetUpdateCBGpuVA() const;

        bool IsInitialized() const { return m_initialized; }
        const std::string& GetLastPipelineError() const { return m_lastPipelineError; }

        uint32_t GetTotalCellCount() const { return m_countX * m_countZ; }
        uint32_t GetCountX() const { return m_countX; }
        uint32_t GetCountZ() const { return m_countZ; }
        float GetOriginX() const { return m_originX; }
        float GetOriginZ() const { return m_originZ; }
        float GetCellSize() const { return m_cellSize; }

    private:
        bool CreatePipeline(IRHIDevice& device);
        bool AllocateBuffers(IRHIDevice& device);
        Resource* GetBufferResource(int index) const;
        Resource* GetConstantBufferResource() const;
        void FillUpdateCB(float dt, float stepDamping, bool withSplash, FluidUpdateCBData& out) const;

        // One CB slot per substep: FluidUpdateCBData (b0) then WaterCurrentCBData (b1).
        // Slot 0 is what GetUpdateCBGpuVA() hands to FluidSurfaceRenderPass.
        static constexpr uint32_t CB_SLOT_SIZE = sizeof(FluidUpdateCBData) + sizeof(WaterCurrentCBData);

        // Grid parameters.
        float    m_originX = -8.0f;
        float    m_originZ = -8.0f;
        float    m_cellSize = 0.25f;
        uint32_t m_countX = 64u;
        uint32_t m_countZ = 64u;
        float    m_surfaceHeight = 0.0f;

        float m_waveSpeed = 4.0f;
        float m_damping   = 0.995f;
        bool  m_enabled   = true;
        SubstepStats m_substepStats;

        SplashDesc m_pendingSplash;
        bool       m_hasPendingSplash = false;

        CurrentSettings    m_currentSettings;
        WindWaveSettings   m_windWaveSettings;
        float              m_windTime = 0.0f;
        WaterCurrentCBData m_currentCB{};
        // Per-cell current (xz, m/s): RWStructuredBuffer<float2>, always in UNORDERED_ACCESS. Raw default
        // heap with undefined contents, so the shader zeroes it on the first step (m_currentNeedsReset).
        Resource m_currentBuffer;
        bool     m_currentNeedsReset = true;

        // Ping-pong (height, velocity) buffers: RWStructuredBuffer<float2> per cell.
        // Steady-state resource state is a combined read state (PIXEL_SHADER_RESOURCE |
        // NON_PIXEL_SHADER_RESOURCE) so either buffer can be sampled by FluidSurface_VS
        // (t0) without a transition; only the buffer selected as this dispatch's write
        // target bounces out to UNORDERED_ACCESS and back inside Update().
        Resource        m_buffer[2];
        RhiBufferHandle m_bufferHandle[2]{};
        Resource*       m_bufferCompat[2] = { nullptr, nullptr };
        uint32_t        m_bufferCapacity = 0u; // allocated cell count
        int             m_readIndex = 0;       // index holding the latest valid state

        Resource        m_cbBuffer;
        RhiBufferHandle m_cbBufferHandle{};
        Resource*       m_cbBufferCompat = nullptr;
        uint8_t*        m_cbMapped = nullptr;

        IRHIDevice* m_device = nullptr;

        Microsoft::WRL::ComPtr<ID3D12RootSignature> m_rootSig;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_pso;

        bool m_initialized      = false;
        bool m_psoMissingLogged = false;
        std::string m_lastPipelineError;
    };

} // namespace SasamiEngine::Renderer

// Same reason as the Foundation headers: the directive sits on
// SasamiEngine so that anything nested under it finds these names by enclosing-namespace lookup.
namespace SasamiEngine { using namespace Renderer; }
