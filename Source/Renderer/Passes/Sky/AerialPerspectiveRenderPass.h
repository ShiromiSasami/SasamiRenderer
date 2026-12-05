#pragma once

#include "Renderer/Graphics/WaterAndAtmosphereSettings.h"

#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"

namespace SasamiEngine::Renderer
{
    // AP-1 (Hillaire 2020 section 5.4, UE SkyAtmosphere "aerial perspective"): scene pixels are hazed by the
    // GPU sky atmosphere between the camera and the surface. AtmosphereSkyGenerator builds the 32^3 froxel
    // volume each frame (Renderer feeds it the camera); this pass samples it once per pixel and composites
    // final = scene * T + S over SceneColor. Active only while the atmosphere sky is on (CinemaApp day cycle).
    // Inserted after the sky (and clouds) and before VolumetricFog. No shadowing of the medium, DX12 only.
    using Renderer::Graphics::AerialPerspectiveSettings;

    class AerialPerspectiveRenderPass : public IRenderPass
    {
    public:
        std::string_view Tag() const override { return "AerialPerspective"; }
        std::string_view PhaseTag() const override { return "Scene"; }
        void BuildRequirements(RenderPassRequirementBuilder& builder) const override;
        void Setup(RenderGraphBuilder& builder) const override;
        bool Execute(const RenderPassContextView& context) const override;

        const AerialPerspectiveSettings& GetSettings() const { return m_settings; }
        void SetSettings(const AerialPerspectiveSettings& settings) { m_settings = settings; }

        // Set by the Renderer each frame: the volume SRV when the atmosphere built it this frame, else {}.
        void SetVolume(GpuDescriptorHandle volumeSrv) { m_volumeSrv = volumeSrv; }
        bool IsActive() const { return m_settings.enabled && m_volumeSrv.ptr != 0; }

    private:
        AerialPerspectiveSettings m_settings;
        GpuDescriptorHandle m_volumeSrv{};
    };
}

namespace SasamiEngine { using namespace Renderer; }
