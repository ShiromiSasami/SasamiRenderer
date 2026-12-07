#pragma once

#include "Renderer/Clouds/VoxelCloudGpuVolume.h"
#include "Renderer/RHI/RhiDevice.h"
#include "Renderer/Voxel/SdfSphereTracer.h"

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::Renderer::Clouds
{
    // One-shot GPU twin of RenderVoxelCloudImage for the CPU comparison (cloud.voxel compare): VoxelCloudImage_CS
    // marches the same camera rays as the CPU through a VoxelCloudGpuVolume and the result is read back as
    // (radiance rgb, transmittance) per pixel, top row first, for ComposeVoxelCloudImage. Waits for the GPU.
    // D3D12 only (the shader-visible descriptor heap of its own is a D3D12 notion here).
    class GpuVoxelCloudMarcher
    {
    public:
        bool Initialize(IRhiDevice& device, std::string& outError);

        bool March(const VoxelCloudGpuVolume& volume, const VoxelCloudRenderSettings& settings,
                   const Voxel::SdfTraceCamera& camera, uint32_t width, uint32_t height,
                   std::vector<float>& outRadianceTransmittance, std::string& outError);

    private:
        IRhiDevice* m_device = nullptr;
        RhiPipelineLayoutHandle m_bindableLayout{};
        RhiPipelineHandle m_bindablePipeline{};
        RhiDescriptorAllocation m_descriptors{};
    };
}

namespace SasamiEngine { using namespace Renderer; }
