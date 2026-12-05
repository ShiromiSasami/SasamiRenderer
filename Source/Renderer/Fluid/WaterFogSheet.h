#pragma once

#include "Renderer/Graphics/FluidSettings.h"

#include <cstddef>

#include "Renderer/Fluid/DynamicWindSources.h"
#include "Renderer/Fluid/VoxelWindFieldBinding.h"
#include "Renderer/RHI/GraphicsDevice.h"

#include <cstdint>
#include <string>
#include <wrl.h>

namespace SasamiEngine::Renderer
{
    class FluidHeightfieldSim;

    // =========================================================================
    // WaterFogSheet (FG-1)
    //
    // A thin fog layer lying on the water heightfield: a 2D density d and velocity u (xz) on a
    // coarse collocated grid over the FluidHeightfieldSim grid, stepped on the GPU
    // (WaterFogSheet_CS.hlsl) as a small stable-fluids solver (Stam 1999):
    //   1. advect d (Catmull-Rom clamped, as the water current W-3) and u (bilinear) semi-Lagrangian,
    //      relax u toward the wind (ambient smoke.wind + DynamicWindSources) by 1 - exp(-dt / windTau),
    //      generate d over the whole water (rate x drifting value noise) and dissipate it by exp(-dt / tau),
    //   2. project u: divergence, `jacobi` Jacobi iterations of the pressure Poisson equation
    //      (warm started from the previous step, p = 0 outside the grid = open boundary), u -= grad p.
    // The projection turns the wind's divergent part (e.g. a source blowing down onto the water) into
    // swirls and lets the sheet drift around it instead of piling up.
    //
    // VolumetricFogRenderPass adds it to the fog medium (VolumetricFog_Common.hlsli
    // WaterFogSheetExtinction): sigma_t += density * d(x, z) * exp(-max(y - h(x, z), 0) / height),
    // h = rest surface + the heightfield's wave height, 0 below the surface. Root CBV b2 (ShadeCB of this
    // class), t6 sheet state, t7 water height. DX12 only; does nothing without the water heightfield.
    // =========================================================================
    class WaterFogSheet
    {
    public:
        struct Stats
        {
            uint32_t countX = 0u;
            uint32_t countZ = 0u;
            float    cellSize = 0.0f;
            uint64_t steps = 0u;
        };

        // b0 of WaterFogSheet_CS.hlsl (WaterFogSimCB), byte for byte.
        struct alignas(256) SimCBData
        {
            float    originX = 0.0f;
            float    originZ = 0.0f;
            float    cellSize = 1.0f;
            float    invCellSize = 1.0f;
            uint32_t countX = 0u;
            uint32_t countZ = 0u;
            float    dt = 0.0f;
            float    windRelax = 0.0f;   // 1 - exp(-dt / windTau)
            float    decay = 1.0f;       // exp(-dt / tau)
            float    rate = 0.0f;
            float    noise = 0.0f;
            float    time = 0.0f;
            float    surfaceHeight = 0.0f;
            uint32_t reset = 0u;         // 1 = state and pressure contents are undefined, start from rest
            uint32_t windCount = 0u;
            float    pad0 = 0.0f;
            float    ambientWind[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            DynamicWindSourceGpu sources[DynamicWindSources::MAX_SOURCES];
            // Offset 336: the projected voxel wind (VoxelWindSampling.hlsli), added in WindAt.
            VoxelWindGridGpu voxelWind;
        };
        static_assert(sizeof(SimCBData) == 512u);
        static_assert(offsetof(SimCBData, voxelWind) == 336u);

        // b2 of VolumetricFog_Common.hlsli (WaterFogShadeCB), byte for byte.
        struct alignas(256) ShadeCBData
        {
            float    sheetGrid[4] = {0.0f, 0.0f, 0.0f, 0.0f};   // origin x, origin z, 1 / cell, unused
            uint32_t sheetCount[4] = {0u, 0u, 0u, 0u};          // count x, count z
            float    waterGrid[4] = {0.0f, 0.0f, 0.0f, 0.0f};   // origin x, origin z, 1 / cell, rest surface y
            uint32_t waterCount[4] = {0u, 0u, 0u, 0u};          // count x, count z, has heights (1/0)
            float    params[4] = {0.0f, 0.0f, 0.0f, 0.0f};      // density, 1 / height, max height above the surface
        };
        static_assert(sizeof(ShadeCBData) == 256u);

        WaterFogSheet() = default;
        ~WaterFogSheet();
        WaterFogSheet(const WaterFogSheet&) = delete;
        WaterFogSheet& operator=(const WaterFogSheet&) = delete;

        const Renderer::Graphics::WaterFogSettings& GetSettings() const { return m_settings; }
        void SetSettings(const Renderer::Graphics::WaterFogSettings& settings);
        Stats GetStats() const;
        const std::string& GetLastError() const { return m_lastError; }

        // Wind for the next Update (the same inputs as the water current).
        void SetWind(const DynamicWindSources& winds, const float ambientWind[3]);
        // The voxel wind for the next Update (root SRVs t1-t4; the read state buffer stands in while
        // the binding is invalid, and the shader does not read it then).
        void SetVoxelWindField(const VoxelWindFieldBinding& binding);

        // Creates the pipeline on first use and (re)allocates the buffers when the grid derived from the
        // water grid changed. Call before the render graph records reads of the sheet (like
        // FluidHeightfieldSim::PrepareFrame); waits for the GPU when it reallocates.
        bool PrepareFrame(IRHIDevice& device, const FluidHeightfieldSim& water);

        // Steps the sheet by dt on cmdList (frame tail, after the fog pass has read this frame's state).
        bool Update(float dt, CommandList& cmdList, const FluidHeightfieldSim& water);

        // True once enabled and stepped at least once: the fog pass may bind the buffers below.
        bool IsActive() const { return m_settings.enabled && m_steps > 0u && m_pso[0] != nullptr; }
        D3D12_GPU_VIRTUAL_ADDRESS GetStateGpuVA() const;   // StructuredBuffer<float4> (d, ux, uz, 0)
        D3D12_GPU_VIRTUAL_ADDRESS GetShadeCBGpuVA() const;

    private:
        static constexpr int KERNEL_COUNT = 4;   // advect, divergence, jacobi, project

        bool CreatePipeline(IRHIDevice& device);
        bool AllocateBuffers(IRHIDevice& device, uint32_t countX, uint32_t countZ);
        void ComputeGrid(const FluidHeightfieldSim& water, uint32_t& countX, uint32_t& countZ, float& cell) const;

        Renderer::Graphics::WaterFogSettings m_settings;
        std::string m_lastError;
        bool        m_pipelineTried = false;

        uint32_t m_countX = 0u;
        uint32_t m_countZ = 0u;
        float    m_cellSize = 1.0f;
        float    m_originX = 0.0f;
        float    m_originZ = 0.0f;
        uint64_t m_steps = 0u;
        float    m_time = 0.0f;
        bool     m_needsReset = true;

        SimCBData m_simCB{};
        VoxelWindFieldBinding m_voxelWind{};

        // state[2]: float4 (d, ux, uz, 0) per cell, ping-pong; the one holding the latest state rests in
        // PIXEL | NON_PIXEL_SHADER_RESOURCE (fog PS t6, advect t0), the other goes to UNORDERED_ACCESS
        // only inside Update. pressure[2] and divergence: float per cell, always UNORDERED_ACCESS.
        Resource m_state[2];
        Resource m_pressure[2];
        Resource m_divergence;
        int      m_readIndex = 0;

        Resource m_cb;              // upload heap: SimCBData then ShadeCBData
        uint8_t* m_cbMapped = nullptr;

        Microsoft::WRL::ComPtr<ID3D12RootSignature> m_rootSig;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_pso[KERNEL_COUNT];
    };
}

namespace SasamiEngine { using namespace Renderer; }
