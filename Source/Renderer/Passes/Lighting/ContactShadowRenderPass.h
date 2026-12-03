#pragma once

#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"

namespace SasamiEngine::Renderer
{
    // One full-screen step of the denoised directional contact shadow:
    //   Mask  (ContactShadowMask_PS)       SceneDepth + GBufferNormal  -> "ContactShadowRaw"
    //   BlurH (ContactShadowBlur_PS H)     "ContactShadowRaw"          -> "ContactShadowBlurTemp"
    //   BlurV (ContactShadowBlur_PS V)     "ContactShadowBlurTemp"     -> "ContactShadow"
    // DeferredLighting_PS reads "ContactShadow" instead of marching inline while the Renderer
    // reports the mask as active (LightCB u_lightCounts.z). Inserted before "Lighting". DX12 only,
    // like the SSAO passes; the native DX11/Vulkan/GL frames have no contact shadows at all.
    class ContactShadowRenderPass : public IRenderPass
    {
    public:
        enum class Stage { Mask, BlurH, BlurV };

        explicit ContactShadowRenderPass(Stage stage) : m_stage(stage) {}

        std::string_view Tag() const override;
        std::string_view PhaseTag() const override { return "Scene"; }
        void BuildRequirements(RenderPassRequirementBuilder& builder) const override;
        void Setup(RenderGraphBuilder& builder) const override;
        bool Execute(const RenderPassContextView& context) const override;

        // Set by the Renderer each frame before the graph is built: false while the blur is off or
        // the targets were not imported, so Setup declares nothing.
        void SetActive(bool active) { m_active = active; }

    private:
        Stage m_stage;
        bool m_active = false;
    };
}

// Same reason as the Foundation headers: the directive sits on
// SasamiEngine so that anything nested under it finds these names by enclosing-namespace lookup.
namespace SasamiEngine { using namespace Renderer; }
