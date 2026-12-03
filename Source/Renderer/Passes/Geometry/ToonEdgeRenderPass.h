#pragma once

#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"

namespace SasamiEngine::Renderer
{
    // Screen-space toon outline (ToonEdge_PS: depth/normal Laplacian + Fresnel-masked inner band),
    // alpha-blended onto SceneColor after "ToonOutline". Reads SceneDepth, GBufferNormal and
    // GBufferSpecularWorkflow (toon selector). Only does work while LightSystem::ToonEdgeSettings::mode
    // is Laplacian or Both (the Renderer sets it active); inserted with the toon preset. DX12 only, like
    // the inverted-hull pass.
    class ToonEdgeRenderPass : public IRenderPass
    {
    public:
        std::string_view Tag() const override { return "ToonEdge"; }
        std::string_view PhaseTag() const override { return "Scene"; }
        void BuildRequirements(RenderPassRequirementBuilder& builder) const override;
        void Setup(RenderGraphBuilder& builder) const override;
        bool Execute(const RenderPassContextView& context) const override;

        void SetActive(bool active) { m_active = active; }

    private:
        bool m_active = false;
    };
}

// Same reason as the Foundation headers: the directive sits on
// SasamiEngine so that anything nested under it finds these names by enclosing-namespace lookup.
namespace SasamiEngine { using namespace Renderer; }
