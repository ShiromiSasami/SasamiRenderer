#pragma once

#include "Renderer/RHI/GraphicsDevice.h"

namespace SasamiEngine::inline Renderer
{
    namespace Resources { class SrvDescriptorAllocator; }
    using Resources::SrvDescriptorAllocator;

    // VF-1b: the froxel fog volume (Wronski 2014), one RGBA16F 3D texture of
    // WIDTH x HEIGHT x SLICES = (in-scatter rgb, transmittance) integrated up to each slice's far edge.
    // VolumetricFogInject_PS writes it through the UAV, VolumetricFog_PS samples it through the SRV
    // (descriptor table: [0] SRV, [1] UAV). The resource rests in UNORDERED_ACCESS between frames;
    // VolumetricFogRenderPass transitions it around the apply draw. DX12-only.
    // VF-1c: two more volumes of the same size hold the per-froxel medium (in-scatter S, extinction
    // sigma_t) of the last frame, ping-ponged: the inject pass reads the previous one (SRV, trilinear,
    // reprojected) and writes the blended current one (UAV). Both rest in UNORDERED_ACCESS.
    class FroxelFogVolume
    {
    public:
        static constexpr uint32_t WIDTH = 160;
        static constexpr uint32_t HEIGHT = 90;
        static constexpr uint32_t SLICES = 64; // must match FROXEL_SLICES in VolumetricFog_Common.hlsli

        bool Initialize(IRHIDevice& device, SrvDescriptorAllocator& allocator);
        bool IsInitialized() const { return m_texture.Get() != nullptr; }

        ID3D12Resource* GetResource() const { return m_texture.Get(); }
        GpuDescriptorHandle GetSrv() const { return m_srvGpu; }
        GpuDescriptorHandle GetUav() const { return m_uavGpu; }

        // History written this frame / read this frame (the other one). Swap after the inject draw.
        ID3D12Resource* GetHistoryWriteResource() const { return m_history[m_historyWrite].Get(); }
        ID3D12Resource* GetHistoryReadResource() const { return m_history[m_historyWrite ^ 1u].Get(); }
        GpuDescriptorHandle GetHistoryWriteUav() const { return m_historyUav[m_historyWrite]; }
        GpuDescriptorHandle GetHistoryReadSrv() const { return m_historySrv[m_historyWrite ^ 1u]; }
        void SwapHistory() { m_historyWrite ^= 1u; }

    private:
        Resource m_texture;
        GpuDescriptorHandle m_srvGpu{};
        GpuDescriptorHandle m_uavGpu{};
        Resource m_history[2];
        GpuDescriptorHandle m_historySrv[2]{};
        GpuDescriptorHandle m_historyUav[2]{};
        uint32_t m_historyWrite = 0;
    };
}
