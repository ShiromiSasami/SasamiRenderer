#pragma once

#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/RayTracing/GpuSoftwareRayTracer.h"
#include "Renderer/Scene/RenderLightProxy.h"

#include <cstdint>
#include <string>
#include <vector>
#include <wrl.h>

namespace SasamiEngine::inline Renderer
{
    // =========================================================================
    // IrradianceProbeGrid
    //
    // Manages a world-space grid of irradiance probes.  Each probe stores
    // L2 Spherical Harmonics (9 float4 = 144 bytes) plus an 8x8 octahedral map of
    // distance moments for DDGI visibility (64 float4 = 1 KB), and is updated
    // incrementally each frame via a compute shader that traces rays
    // through the SWRT BVH.
    //
    // Bake/update model:
    //   - Up to kProbesPerFrame probes are updated per call to UpdateProbes().
    //   - A round-robin counter advances until every probe has been dispatched
    //     at least once; IsBaked() then becomes true.
    //   - Runtime callers must explicitly reset the bake state before starting
    //     another pass. This keeps the current BakeGI path finite instead of
    //     silently writing the probe buffer forever.
    //   - Per-probe SH is blended with an exponential moving average (EMA)
    //     controlled by m_emaAlpha, giving smooth temporal convergence.
    //
    // Integration:
    //   - GetProbeDataSrv() ↁEbind to t10 in PBR_PS (read-only)
    //   - GetProbeGridCbGpuAddress() ↁEbind to b2 in PBR_PS (GIProbeGridCB)
    // =========================================================================
    class IrradianceProbeGrid
    {
    public:
        // CPU-side CB that mirrors GIProbeGridCB in GI_Common.hlsli
        struct alignas(256) GIProbeGridCBData
        {
            float    probeOrigin[3];
            float    giIntensity;
            float    probeSpacing[3];
            float    giEnabled;         // 1.0f = enabled
            uint32_t probeCountX;
            uint32_t probeCountY;
            uint32_t probeCountZ;
            uint32_t probeTotalCount;
            float    probeBackfaceThreshold; // probe classification (GI_ProbeClassWeight), >= 1 = off
            float    probeNormalBias;   // shading-point offset along the normal, x min(spacing)
            float    probeDataValid;    // 1.0f = a finished bake is in the buffer, also while GI is off (sky visibility)
            float    probeGridPad;
        };
        static_assert(sizeof(GIProbeGridCBData) == 256u); // alignas(256) pads to 256; raw data is 64 bytes

        // CPU-side CB that mirrors GIUpdateCB in GI_ProbeUpdate_CS.hlsl
        struct alignas(256) GIUpdateCBData
        {
            float    probeOrigin[3];
            uint32_t probeTotalCount;      // stored probes (GetTotalProbeCount), not countX*countY*countZ
            float    probeSpacing[3];
            uint32_t twoSidedHits;         // 0 = reject back faces, 1 = shade them with the flipped normal, 2 = classify rays (debug)
            uint32_t probeCountX;
            uint32_t probeCountY;
            uint32_t probeCountZ;
            uint32_t baseProbeIndex;

            float    emaAlpha;
            float    maxTraceDistance;
            float    shadowBias;
            uint32_t frameIndex;

            float    dirLightDir[3];
            float    dirLightIntensity;
            float    dirLightColor[3];
            float    ambientIntensity;

            float    ambientColor[3];
            uint32_t probesThisDispatch;

            // Punctual lights (point + spot) contributing to probe-ray hit shading.
            uint32_t pointLightCount;
            uint32_t spotLightCount;
            uint32_t punctualLightFalloff; // RendererEnums::PunctualLightFalloff
            float    bounceGain;           // Multi-bounce weight read from the probe buffer itself

            uint32_t visibilityReset;      // 1 = the pass discards the stored visibility moments
            float    visibilityMinAlpha;   // lower bound of the per-pass visibility blend weight
            float    probeBackfaceThreshold; // probe classification in the bounce lookup, >= 1 = off
            float    skyRadianceScale;     // miss rays only (SA-3c); the hit-side flat ambient keeps ambientIntensity

            uint32_t relocatePass;         // 1 = the dispatch only moves the probes (GI_RelocateProbe)
            uint32_t resetProbeOffset;     // 1 = start from the grid points (offset 0)
            float    relocationPad[2];
        };
        static_assert(sizeof(GIUpdateCBData) == 256u); // alignas(256) pads to 256; raw data is 160 bytes

        // Per probe in the probe buffer: kShCoefficientCount float4 of irradiance SH, and after
        // every probe's SH, kVisibilityTexels float4 of octahedral distance moments (DDGI visibility,
        // Shaders/RayTracing/GI/GI_ProbeVisibility.hlsli, GI_VIS_TEXELS).
        static constexpr uint32_t kShCoefficientCount = 9u;
        static constexpr uint32_t kVisibilityTexels = 64u;
        static constexpr uint32_t kElementsPerProbe = kShCoefficientCount + kVisibilityTexels;
        // Sparse layout (todo111): probes are stored only at the grid points SetProbeMask keeps. After
        // the visibility block the buffer holds two index maps, 4 entries per float4, as floats (exact
        // below 2^24): grid point -> stored probe (-1 = none), then stored probe -> grid point
        // (GI_GridToProbeElement / GI_ProbeToGridElement in GI_ProbeVisibility.hlsli).
        static constexpr uint32_t kMaxGridProbes = 1u << 24;

        struct UpdateDesc
        {
            // Directional light data (same as SWRT reflection)
            float dirLightDir[3]   = { 0.0f, -1.0f, 0.0f };
            float dirLightIntensity = 1.0f;
            float dirLightColor[3] = { 1.0f, 1.0f, 1.0f };
            float ambientColor[3]  = { 0.1f, 0.1f, 0.1f };
            float ambientIntensity = 1.0f;
            // Scale on the procedural sky a probe ray sees on a miss (SA-3c,
            // RenderSettings::giSkyRadianceScale). Does not touch the hit-side ambient.
            float skyRadianceScale = 1.0f;
            float shadowBias       = 0.005f;
            uint32_t frameIndex    = 0;
            // Continuous mode: blend each refresh pass into the previous full pass with
            // m_emaAlpha instead of overwriting it. Only meaningful once a full pass has
            // produced valid data (HasEverBaked), since the buffer starts zeroed.
            bool blendWithHistory  = false;

            // Punctual lights contributing to probe-ray hit shading, reusing the same
            // scene light descriptors the SWRT reflection/ReSTIR paths consume.
            // Null/empty = no punctual-light contribution (directional light + sky only).
            const std::vector<RenderPointLight>* pointLights = nullptr;
            const std::vector<RenderSpotLight>*  spotLights  = nullptr;
            uint32_t punctualLightFalloff = 2u; // RendererEnums::PunctualLightFalloff
            // Weight of the multi-bounce term (DDGI sec. 4): probe-ray hits also reflect the
            // irradiance the grid already holds there. 0 = direct light + emissive only.
            float bounceGain = 0.0f;
            // Shade back-face hits with the flipped normal instead of rejecting them (DDGI
            // rejects them because they mean the probe sits inside geometry).
            // 2 = debug: store each probe's miss / front / back-face ray shares instead of radiance.
            uint32_t backfaceMode = 0u;
            // First pass of a new bake: the stored visibility moments are dropped instead of
            // blended (they describe the geometry, so later passes of the same bake add rays).
            bool resetVisibility = false;
            // Probe relocation (RTXGI DDGIProbeRelocationCS): this pass only moves probes out of
            // geometry, and does not count as baked data (m_everBaked stays as it was).
            bool relocatePass = false;
            // Start from the grid points instead of the offsets stored by an earlier bake.
            bool resetProbeOffset = false;
        };

        IrradianceProbeGrid();
        ~IrradianceProbeGrid();

        IrradianceProbeGrid(const IrradianceProbeGrid&) = delete;
        IrradianceProbeGrid& operator=(const IrradianceProbeGrid&) = delete;

        // Call once at startup (after GpuSoftwareRayTracer is initialised).
        bool Initialize(IRHIDevice& device);

        // Configure probe grid extents.  Safe to call before Initialize().
        // Flush for the same reason as SetGiIntensity below: these feed the probe grid CB.
        void SetGridOrigin(float x, float y, float z)  { m_originX=x; m_originY=y; m_originZ=z; FlushGridCB(); }
        void SetGridSpacing(float x, float y, float z) { m_spacingX=x; m_spacingY=y; m_spacingZ=z; FlushGridCB(); }
        void SetGridCount(uint32_t cx, uint32_t cy, uint32_t cz);

        // Auto-fit the grid to cover the given world AABB with a margin.
        void FitToSceneBounds(float bMinX, float bMinY, float bMinZ,
                               float bMaxX, float bMaxY, float bMaxZ,
                               float margin = 2.0f);

        // Same as FitToSceneBounds(), but first picks a uniform spacing so the resulting
        // probe count stays within `probeBudget`. Spacing is never made finer than the
        // current spacing, so this can only coarsen an existing layout, never refine it.
        // A zero budget behaves exactly like FitToSceneBounds().
        void FitToSceneBoundsWithBudget(float bMinX, float bMinY, float bMinZ,
                                        float bMaxX, float bMaxY, float bMaxZ,
                                        float margin,
                                        std::uint32_t probeBudget);

        // Setters that change what FillProbeGridCB writes must flush, or the new value never
        // reaches the GPU: the only other flush points are Initialize(), AllocateProbeBuffer()
        // and UpdateProbes(), and UpdateProbes() is never called in Raster mode. Without this,
        // the GI intensity slider, `render.gi` and the value loaded from a scene all silently
        // did nothing once the bake had finished. SetGridCount and FitToSceneBounds* are not in
        // this list on purpose -- they reallocate, and AllocateProbeBuffer() already flushes.
        // FlushGridCB() is a no-op until the CB is mapped, so calling these before Initialize()
        // is safe.
        float GetGiIntensity()     const { return m_giIntensity; }
        void  SetGiIntensity(float v)   { m_giIntensity = (v >= 0.0f) ? v : 0.0f; FlushGridCB(); }
        bool  GetEnabled()         const { return m_enabled; }
        void  SetEnabled(bool e)         { m_enabled = e; FlushGridCB(); }
        // Probe classification (RTXGI DDGIProbeClassification): probes whose visibility rays hit
        // back faces more often than this share sit inside geometry and are left out of the blend.
        // The share is written by every bake pass, so changing it needs no rebake. >= 1 = off.
        float GetBackfaceThreshold() const { return m_backfaceThreshold; }
        void  SetBackfaceThreshold(float t) { m_backfaceThreshold = (t > 0.0f) ? t : 0.25f; FlushGridCB(); }
        // Normal offset of the shading lookup (GI_SampleProbeGrid) as a share of the smallest probe
        // spacing; 0.25 is the value that was hard-coded before. Needs no rebake (the bake's bounce
        // lookup keeps 0.25).
        float GetNormalBias() const { return m_normalBias; }
        void  SetNormalBias(float b) { m_normalBias = (b >= 0.0f) ? b : 0.25f; FlushGridCB(); }
        float GetEmaAlpha()        const { return m_emaAlpha; }
        void  SetEmaAlpha(float a)       { m_emaAlpha = (a > 0.0f && a <= 1.0f) ? a : 0.1f; }
        float GetMaxTraceDistance()const { return m_maxTraceDistance; }
        void  SetMaxTraceDistance(float d) { m_maxTraceDistance = (d > 0.0f) ? d : 50.0f; }

        // Dispatch the probe update compute shader.
        // bvhAddrs must be valid (obtained from GpuSoftwareRayTracer::GetBvhGpuAddresses).
        bool UpdateProbes(const UpdateDesc& desc,
                          const GpuSoftwareRayTracer::BvhGpuAddresses& bvhAddrs,
                          IRHIDevice& device,
                          CommandList& cmdList);

        // Bindings for PBR_PS (valid after Initialize).
        D3D12_GPU_VIRTUAL_ADDRESS GetProbeDataGpuVA()       const;
        D3D12_GPU_VIRTUAL_ADDRESS GetProbeGridCbGpuAddress() const;

        bool IsInitialized() const { return m_initialized; }
        bool IsBaked()        const { return m_initialized && m_totalProbesDispatched >= GetTotalProbeCount(); }
        // Unlike IsBaked(), stays true across ResetBakeState() (continuous-mode passes,
        // manual rebakes) until the buffer is actually reallocated/cleared.
        bool HasEverBaked()   const { return m_everBaked; }
        // Set while the Renderer's explicit bake (StepGIBake) owns the probe dispatches. The
        // SWRT executor's implicit bake then stays out: both advanced the same round-robin index,
        // so with SWRT reflections/RTAO on in Raster mode every other 512-probe batch was written
        // by the SWRT call with its own settings (seen 2026-11-03 with a classify bake).
        void SetExplicitBakeActive(bool active) { m_explicitBakeActive = active; }
        bool IsExplicitBakeActive() const { return m_explicitBakeActive; }
        const std::string& GetLastPipelineError() const { return m_lastPipelineError; }
        uint32_t GetBakedProbeCount() const;
        static constexpr uint32_t GetProbesPerBakeStep() { return kProbesPerFrame; }
        void  ResetBakeState();
        bool  ReallocAndClearProbeBuffer(IRHIDevice& device);
        uint64_t GetProbeDataSizeBytes() const;
        bool  ExportProbeData(IRHIDevice& device, std::vector<uint8_t>& outData) const;
        bool  ImportProbeData(IRHIDevice& device, const void* data, uint64_t sizeInBytes);

        // Keeps probes only at the grid points whose entry is non-zero (one per grid point, x fastest,
        // as GI_ProbeLinearIndex). Empty, all zero, or a size that does not match the grid keeps every
        // grid point. Takes effect at the next reallocation (ReallocAndClearProbeBuffer), like
        // SetGridCount; a grid size change drops the mask.
        void SetProbeMask(std::vector<uint8_t> mask);
        bool IsSparse() const { return GetTotalProbeCount() != GetGridProbeCount(); }

        // Stored probes: what the bake dispatches, the buffer holds and the progress counts.
        uint32_t GetTotalProbeCount() const { return static_cast<uint32_t>(m_probeGridIndex.size()); }
        // Grid points (countX * countY * countZ), stored or not.
        uint32_t GetGridProbeCount() const { return m_countX * m_countY * m_countZ; }
        // False when the grid has more points than the float index maps address (or than uint32 holds).
        bool IsGridAddressable() const
        {
            return static_cast<uint64_t>(m_countX) * m_countY * m_countZ <= kMaxGridProbes;
        }
        uint32_t GetCountX() const { return m_countX; }
        uint32_t GetCountY() const { return m_countY; }
        uint32_t GetCountZ() const { return m_countZ; }
        float GetOriginX() const { return m_originX; }
        float GetOriginY() const { return m_originY; }
        float GetOriginZ() const { return m_originZ; }
        float GetSpacingX() const { return m_spacingX; }
        float GetSpacingY() const { return m_spacingY; }
        float GetSpacingZ() const { return m_spacingZ; }

        // Editor probe inspection (task 20261031-todo227 V5).
        // Stored probe -> grid point, ascending: walk this to visit only the probes the buffer holds.
        const std::vector<uint32_t>& GetStoredGridIndices() const { return m_probeGridIndex; }
        // Stored probe index of a grid point, or -1 when the sparse layout keeps no probe there.
        int32_t FindStoredProbe(uint32_t gridIndex) const;
        // World position of a grid point (where DebugProbeGrid_VS draws it; the relocation offset is not added).
        void GetGridPointPosition(uint32_t gridIndex, float outPosition[3]) const;
        // Copies one stored probe's SH (kShCoefficientCount float4: .rgb irradiance SH, .w as in GI_Common.hlsli)
        // back from the GPU with a one-shot copy and a wait, like ExportProbeData. False while the buffer does not
        // match the current layout (a reallocation is pending) or when the backend has no D3D12 resource
        // (D3D12 only: DX11 / Vulkan / OpenGL readback is not written, debt).
        bool ReadProbeSh(IRHIDevice& device, uint32_t storedIndex, float outSh[kShCoefficientCount][4]) const;
        // CPU twin of GI_EvaluateProbeSH (GI_Common.hlsli): irradiance for the unit normal n, clamped at 0.
        static void EvaluateIrradianceSh(const float sh[kShCoefficientCount][4], const float n[3], float outRgb[3]);

        // Writes current grid parameters (origin, spacing, counts) to the persistently-mapped
        // GPU constant buffer immediately.  Call after any parameter change to ensure the
        // debug visualization reflects the new layout without waiting for UpdateProbes().
        // Declared const so it can be called from DebugProbeGridRenderPass::Execute (which is const).
        void FlushGridCB() const;

    private:
        bool CreatePipeline(IRHIDevice& device);
        bool AllocateProbeBuffer(IRHIDevice& device, const void* initialData = nullptr);
        // Rebuilds m_probeGridIndex from m_probeMask and the grid size.
        void RebuildProbeIndex();
        // The two index maps after the visibility block, as float4-packed floats.
        std::vector<float> BuildProbeMapData() const;
        uint64_t GetProbeBufferElementCount() const;
        // Copies BuildProbeMapData into a freshly zeroed probe buffer (one-shot submit + wait).
        bool UploadProbeMaps(IRHIDevice& device);
        Resource* GetProbeBufferResource() const;
        // Copies byteSize bytes at byteOffset of the probe buffer (in PIXEL_SHADER_RESOURCE) to out:
        // one-shot command list on the direct queue, waits for the GPU before and after.
        bool ReadProbeBufferBytes(IRHIDevice& device, uint64_t byteOffset, uint64_t byteSize, void* out) const;
        Resource* GetConstantBufferResource() const;
        void FillProbeGridCB(GIProbeGridCBData& out) const;
        void FillUpdateCB(const UpdateDesc& desc, uint32_t baseIdx,
                          uint32_t count, GIUpdateCBData& out) const;
        // Converts desc.pointLights/spotLights into the GPU light-buffer layout and writes
        // them into m_lightDataMapped, capped to kMaxPointLights/kMaxSpotLights (same cap
        // FillUpdateCB uses for pointLightCount/spotLightCount).
        void FillLightDataBuffer(const UpdateDesc& desc) const;

        // Grid parameters
        float    m_originX  = 0.0f, m_originY = 0.0f,  m_originZ = 0.0f;
        float    m_spacingX = 2.0f, m_spacingY = 2.0f, m_spacingZ = 2.0f;
        uint32_t m_countX   = 8u,   m_countY   = 4u,   m_countZ   = 8u;
        std::vector<uint8_t>  m_probeMask;      // per grid point; empty = every grid point
        std::vector<uint32_t> m_probeGridIndex; // stored probe -> grid point

        float    m_giIntensity      = 1.0f;
        float    m_emaAlpha         = 0.1f;   // 10% new sample each update
        float    m_maxTraceDistance = 50.0f;
        bool     m_enabled          = true;
        float    m_backfaceThreshold = 0.25f; // RTXGI probeFixedRayBackfaceThreshold
        float    m_normalBias = 0.25f;

        // Probe data GPU buffer  (RWStructuredBuffer<float4>, kElementsPerProbe float4 per probe)
        Resource m_probeBuffer;
        RhiBufferHandle m_probeBufferHandle{};
        Resource* m_probeBufferCompat = nullptr;
        uint64_t m_probeBufferCapacity = 0u;  // allocated float4 elements (GetProbeBufferElementCount)

        // Descriptor heap: [0] SRV (probe data, for PBR_PS), [1] UAV (for update CS)
        DescriptorHeap m_descHeap;
        UINT           m_descStride = 0u;
        GpuDescriptorHandle m_probeSrv{};     // slot 0: t10 in PBR_PS
        GpuDescriptorHandle m_probeUav{};     // slot 1: u0 in update CS

        // Persistently-mapped upload CB:
        //   [0]: GIProbeGridCBData (48 bytes, padded to 256)
        //   [1]: GIUpdateCBData    (96 bytes, padded to 256)
        Resource m_cbBuffer;
        RhiBufferHandle m_cbBufferHandle{};
        Resource* m_cbBufferCompat = nullptr;
        mutable uint8_t* m_cbMapped = nullptr;
        IRHIDevice* m_device = nullptr;

        // Punctual light data (persistently-mapped upload buffer, bound as raw root SRVs
        // t6/t7 — same binding style as the BVH buffers, no descriptor view needed).
        // Layout: GIPointLightGpu[kMaxPointLights] | GISpotLightGpu[kMaxSpotLights]
        Resource m_lightDataBuffer;
        uint8_t* m_lightDataMapped = nullptr;
        static constexpr uint32_t kMaxPointLights = 256u;
        static constexpr uint32_t kMaxSpotLights  = 128u;

        // Compute pipeline. Owned by the device (CreateRhiPipelineLayout / CreateRhiComputePipeline); borrowed here.
        ID3D12RootSignature* m_rootSig = nullptr;
        ID3D12PipelineState* m_pso = nullptr;

        // Round-robin update state
        uint32_t m_nextProbeIdx = 0u;
        // Update-CB ring (see Initialize): more slots than frames in flight times dispatches per frame.
        static constexpr uint32_t kUpdateCbRing = 8u;
        uint32_t m_updateCbSlot = 0u;
        // Rays per bake frame = kProbesPerFrame * kRaysPerProbe (64, in GI_ProbeUpdate_CS.hlsl).
        // 32 meant 2,048 rays/frame, which took minutes to bake a scene-sized grid for no good
        // reason -- that is nothing for the GPU. 512 gives 32,768 rays/frame and turns a ~2.6
        // minute bake into ~10 seconds. Baking is a transient state with a progress readout, so
        // the heavier frames while it runs are acceptable.
        static constexpr uint32_t kProbesPerFrame = 512u;

        bool     m_initialized           = false;
        uint32_t m_totalProbesDispatched = 0u;
        bool     m_explicitBakeActive    = false;
        // Sticky across ResetBakeState(): once a full pass over the grid has ever
        // completed, lighting keeps consuming probe data through subsequent passes
        // (continuous mode) instead of blacking out while a new pass converges.
        bool     m_everBaked             = false;
        bool     m_psoMissingLogged      = false;
        std::string m_lastPipelineError;
    };

} // namespace SasamiEngine::Renderer
