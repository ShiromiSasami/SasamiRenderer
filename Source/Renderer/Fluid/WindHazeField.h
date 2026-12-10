#pragma once

#include "Renderer/Settings/FluidSettings.h"

#include <cstddef>

#include "Renderer/Fluid/DynamicWindSources.h"
#include "Renderer/Fluid/VoxelWindFieldBinding.h"
#include "Renderer/RHI/GraphicsDevice.h"

#include <cstdint>
#include <string>

namespace SasamiEngine::inline Renderer
{
    namespace Resources { class SrvDescriptorAllocator; }
    using Resources::SrvDescriptorAllocator;

    // =========================================================================
    // WindHazeField (FG-2)
    //
    // Haze over a wide area: a coarse 3D density d (default 64 x 16 x 64 cells of 2 m) in a window centred
    // on the camera (snapped to whole cells), stepped on the GPU (WindHaze_CS.hlsl) once per frame:
    // semi-Lagrangian advection by the wind (ambient smoke.wind + DynamicWindSources + the projected voxel
    // wind, the same WindAt as WaterFogSheet), generation rate x drifting value noise x exp(-(y - base) /
    // height), dissipation exp(-dt / tau). The wind is used as given, without a pressure projection: the
    // voxel wind is already projected and the haze has no velocity of its own. Cells the window moves onto,
    // and back traces leaving the previous window, start at the local steady state rate * tau * pattern.
    //
    // The state buffer is self-describing: StructuredBuffer<float>, HEADER_FLOATS header (window origin,
    // 1 / cell, counts, extinction per unit density) written by the kernel, then the cells x-fastest.
    // VolumetricFogRenderPass binds it at t9 (root table 14) and adds density * d(p) to the fog medium in
    // both the froxel inject and the march (VolumetricFog_Common.hlsli WindHazeExtinction).
    // DX12 only (debt, as the rest of the fog).
    // =========================================================================
    class WindHazeField
    {
    public:
        static constexpr uint32_t HEADER_FLOATS = 16u;

        // b0 of WindHaze_CS.hlsl (WindHazeSimCB), byte for byte.
        struct alignas(256) SimCBData
        {
            float    origin[4] = {0.0f, 0.0f, 0.0f, 1.0f};       // xyz window origin (cell centre 0), w cell size
            float    prevOrigin[4] = {0.0f, 0.0f, 0.0f, 1.0f};   // xyz previous window origin, w 1 / cell size
            uint32_t count[4] = {0u, 0u, 0u, 0u};                // xyz cells, w reset (1 = state undefined)
            float    params[4] = {0.0f, 1.0f, 0.0f, 0.0f};       // x dt, y exp(-dt / tau), z rate, w noise
            float    shape[4] = {0.0f, 1.0f, 0.0f, 1.0f};        // x time, y 1 / height, z base, w tau
            float    ambientWind[4] = {0.0f, 0.0f, 0.0f, 0.0f};  // xyz, w extinction per unit density
            uint32_t windCount[4] = {0u, 0u, 0u, 0u};
            DynamicWindSourceGpu sources[DynamicWindSources::MAX_SOURCES];
            VoxelWindGridGpu voxelWind;
        };
        static_assert(sizeof(SimCBData) == 512u);
        static_assert(offsetof(SimCBData, voxelWind) == 368u);

        WindHazeField() = default;
        ~WindHazeField();
        WindHazeField(const WindHazeField&) = delete;
        WindHazeField& operator=(const WindHazeField&) = delete;

        const Renderer::Settings::WindHazeSettings& GetSettings() const { return m_settings; }
        void SetSettings(const Renderer::Settings::WindHazeSettings& settings);
        Renderer::Settings::WindHazeStats GetStats() const;
        const std::string& GetLastError() const { return m_lastError; }

        void SetWind(const DynamicWindSources& winds, const float ambientWind[3]);
        void SetVoxelWindField(const VoxelWindFieldBinding& binding);

        // Creates the pipeline and the two SRV descriptors on first use and (re)allocates the buffers when
        // the cell counts changed. Call before the render graph records the fog pass; waits for the GPU
        // when it reallocates.
        bool PrepareFrame(IRHIDevice& device, SrvDescriptorAllocator& allocator);

        // Moves the window to the camera and steps the field by dt on cmdList (frame tail, after the fog
        // pass has read this frame's state).
        bool Update(float dt, CommandList& cmdList, const float cameraPos[3]);

        // True once enabled and stepped at least once: the fog pass may bind GetStateSrv().
        bool IsActive() const { return m_settings.enabled && m_steps > 0u && m_pso != nullptr; }
        GpuDescriptorHandle GetStateSrv() const { return m_srvGpu[m_readIndex]; }

    private:
        bool CreatePipeline(IRHIDevice& device);
        bool AllocateBuffers(IRHIDevice& device, uint32_t countX, uint32_t countY, uint32_t countZ);

        Renderer::Settings::WindHazeSettings m_settings;
        std::string m_lastError;
        bool        m_pipelineTried = false;

        uint32_t m_count[3] = {0u, 0u, 0u};
        float    m_origin[3] = {0.0f, 0.0f, 0.0f};
        uint64_t m_steps = 0u;
        float    m_time = 0.0f;
        bool     m_needsReset = true;

        SimCBData m_simCB{};
        VoxelWindFieldBinding m_voxelWind{};

        // state[2]: header + float per cell, ping-pong; the latest rests in PIXEL | NON_PIXEL_SHADER_RESOURCE
        // (fog PS t9, advect t0), the other goes to UNORDERED_ACCESS only inside Update.
        Resource m_state[2];
        int      m_readIndex = 0;
        CpuDescriptorHandle m_srvCpu[2]{};
        GpuDescriptorHandle m_srvGpu[2]{};

        Resource m_cb;              // upload heap: SimCBData
        uint8_t* m_cbMapped = nullptr;

        // Borrowed from the device (created through IRhiDevice, released with it).
        ID3D12RootSignature* m_rootSig = nullptr;
        ID3D12PipelineState* m_pso = nullptr;
    };
}
