#pragma once

#include "Renderer/Clouds/VoxelCloudGpuVolume.h"
#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"
#include "Renderer/RHI/GraphicsDevice.h"

#include <cstdint>
#include <string>

namespace SasamiEngine::Renderer
{
    namespace Resources { class SrvDescriptorAllocator; }

    // Voxel cloud (Nubis^3 style, Docs/Notes/clouds.md) in the frame: a full-screen triangle whose pixel shader
    // (VoxelCloud_PS.hlsl) runs the CPU reference's march (VoxelCloudMarcher MarchRay) up to the scene depth and
    // blends premultiplied (radiance, 1 - transmittance) over SceneColor. The sun, ambient and every look value are
    // the cloud's own settings (cloud.voxel), not the scene light; exposure is left to the tone mapper.
    // The cloud's textures sit in a table of the renderer's main SRV heap and the CB comes from PushCameraCB:
    // DX12-only for now (debt, as ParticleVolumeRenderPass; the render graph itself does not run on the other
    // backends).
    class VoxelCloudRenderPass : public IRenderPass
    {
    public:
        std::string_view Tag()      const override { return "VoxelCloud"; }
        std::string_view PhaseTag() const override { return "Scene"; }
        void BuildRequirements(RenderPassRequirementBuilder& builder) const override;
        void Setup(RenderGraphBuilder& builder) const override;
        bool Execute(const RenderPassContextView& context) const override;

        bool Initialize(IRHIDevice& device, Resources::SrvDescriptorAllocator& allocator, std::string& outError);
        // Releases the textures (waits for the GPU). Call before the device goes away.
        void Shutdown();

        // Uploads the fields and noise unless `version` is the one already uploaded.
        bool SetCloud(const Clouds::VoxelCloudFields& fields, const Clouds::VoxelCloudNoise& noise, uint64_t version,
                      std::string& outError);
        void SetSettings(const Clouds::VoxelCloudRenderSettings& settings) { m_settings = settings; }

        const Clouds::VoxelCloudGpuVolume& Volume() const { return m_volume; }
        bool IsInitialized() const { return m_device != nullptr; }
        bool IsEnabled()     const { return m_enabled; }
        void SetEnabled(bool e)    { m_enabled = e; }

    private:
        IRHIDevice* m_device = nullptr;
        RhiPipelineLayoutHandle m_pipelineLayoutBindable{};
        RhiPipelineHandle       m_pipelineBindable{};
        CpuDescriptorHandle m_tableCpu{};
        GpuDescriptorHandle m_tableGpu{};
        uint32_t m_increment = 0;

        Clouds::VoxelCloudGpuVolume m_volume;
        Clouds::VoxelCloudRenderSettings m_settings;
        uint64_t m_version = ~0ull;
        bool m_enabled = false;
    };
}

namespace SasamiEngine { using namespace Renderer; }
