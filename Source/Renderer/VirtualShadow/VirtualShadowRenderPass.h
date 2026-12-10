#pragma once

#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"
#include "Renderer/VirtualShadow/VirtualShadowFrameRenderer.h"

namespace SasamiEngine::inline Renderer::VirtualShadow
{
    // Stage VSM-V3b: fills the virtual shadow map every frame (VirtualShadowFrameRenderer) from
    // "SceneDepth" and the scene's static shadow casters. Inserted before "Lighting" by
    // `render.vsm frame 1`, after every pass that writes the GBuffer depth (MeshShader, Crowd).
    // Nothing reads the pool yet (V4: DeferredLighting lookup). DX12 only, like the frame renderer.
    // Skinned casters are not drawn yet (drawSkinnedShadowItems also draws the crowd with its own PSO).
    class VirtualShadowRenderPass : public IRenderPass
    {
    public:
        std::string_view Tag() const override { return "VirtualShadow"; }
        std::string_view PhaseTag() const override { return "Scene"; }
        void BuildRequirements(RenderPassRequirementBuilder& builder) const override;
        void Setup(RenderGraphBuilder& builder) const override;
        bool Execute(const RenderPassContextView& context) const override;

        void SetEnabled(bool enabled) { m_enabled = enabled; }
        bool IsEnabled() const { return m_enabled; }
        // Execute is const in the pass interface; the frame renderer keeps per-frame rings and status.
        VirtualShadowFrameRenderer& FrameRenderer() const { return m_frameRenderer; }

    private:
        bool m_enabled = false;
        mutable VirtualShadowFrameRenderer m_frameRenderer;
    };
}
