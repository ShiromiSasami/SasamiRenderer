#pragma once

#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"

namespace SasamiEngine::inline Renderer
{
    // One full-screen step of the separable screen-space subsurface scattering:
    //   BlurH (SubsurfaceBlur_PS PSBlurH)  "SubsurfaceDiffuse"  -> "SubsurfaceBlurTemp"
    //   BlurV (SubsurfaceBlur_PS PSBlurV)  "SubsurfaceBlurTemp" -> SceneColor (additive)
    // DeferredLighting PSMainSubsurface writes the diffuse light of ShadingModel::Subsurface pixels to
    // "SubsurfaceDiffuse" and only their specular to SceneColor; the blurred diffuse is added back here.
    // Inserted right after "Lighting". DX12 deferred only: the forward and native DX11 / Vulkan / GL paths
    // shade Subsurface as Standard (debt, Docs/Notes/subsurface-scattering.md).
    class SubsurfaceScatteringRenderPass : public IRenderPass
    {
    public:
        enum class Stage { BlurH, BlurV };

        explicit SubsurfaceScatteringRenderPass(Stage stage) : m_stage(stage) {}

        std::string_view Tag() const override;
        std::string_view PhaseTag() const override { return "Scene"; }
        void BuildRequirements(RenderPassRequirementBuilder& builder) const override;
        void Setup(RenderGraphBuilder& builder) const override;
        bool Execute(const RenderPassContextView& context) const override;

        // Set by the Renderer each frame before the graph is built: false while render.sss is off or the
        // targets were not imported, so Setup declares nothing.
        void SetActive(bool active) { m_active = active; }

    private:
        Stage m_stage;
        bool m_active = false;
    };
}
