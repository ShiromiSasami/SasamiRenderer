#pragma once

#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"

namespace SasamiEngine::Render
{
    // Underwater fog of stage 4g-1 (CinemaApp, Underwater_PS.hlsl): while the camera is under the CPU ocean,
    // every pixel is attenuated by the water between it and the camera and gets the water's in-scatter.
    // Full-screen triangle over SceneColor, reading the UnderwaterBackdropCopy snapshot (t0) and SceneDepth
    // (t1). Inserted after "FoamSprites" (else "OceanSurface") by the Renderer; does nothing above the water.
    // DX12-only debt like the rest of the ocean (descriptor tables of the frame's SRV heap).
    struct UnderwaterSettings
    {
        bool  enabled = true;
        float scattering = 0.08f;    // 1/m, grey sigma_s added to the absorption (by eye)
        float maxDistance = 60.0f;   // m, sky / far pixels
    };

    class UnderwaterRenderPass : public IRenderPass
    {
    public:
        std::string_view Tag() const override { return "Underwater"; }
        std::string_view PhaseTag() const override { return "Scene"; }
        void BuildRequirements(RenderPassRequirementBuilder& builder) const override;
        void Setup(RenderGraphBuilder& builder) const override;
        bool Execute(const RenderPassContextView& context) const override;

        bool Initialize(IRHIDevice& device);
        bool IsInitialized() const { return m_initialized; }
        const UnderwaterSettings& GetSettings() const { return m_settings; }
        void SetSettings(const UnderwaterSettings& settings) { m_settings = settings; }

    private:
        RhiPipelineLayoutHandle m_pipelineLayout{};
        RhiPipelineHandle m_pipeline{};
        RhiPipelineLayoutHandle m_pipelineLayoutBindable{};
        RhiPipelineHandle m_pipelineBindable{};
        UnderwaterSettings m_settings;
        bool m_initialized = false;
    };
}

namespace SasamiEngine { using namespace Render; }
