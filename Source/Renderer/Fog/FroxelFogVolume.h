#pragma once

#include "Renderer/RHI/GraphicsDevice.h"

namespace SasamiEngine::Render
{
    class SrvDescriptorAllocator;

    // VF-1b: the froxel fog volume (Wronski 2014), one RGBA16F 3D texture of
    // WIDTH x HEIGHT x SLICES = (in-scatter rgb, transmittance) integrated up to each slice's far edge.
    // VolumetricFogInject_PS writes it through the UAV, VolumetricFog_PS samples it through the SRV
    // (descriptor table: [0] SRV, [1] UAV). The resource rests in UNORDERED_ACCESS between frames;
    // VolumetricFogRenderPass transitions it around the apply draw. DX12-only.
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

    private:
        Resource m_texture;
        GpuDescriptorHandle m_srvGpu{};
        GpuDescriptorHandle m_uavGpu{};
    };
}
