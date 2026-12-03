#pragma once

#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"

#include <memory>

namespace SasamiEngine::Renderer
{
    class FoamSpriteRenderPass;

    // First pass of the foam composite of Akinci, Dippel, Akinci & Teschner 2013 ("Screen Space Foam
    // Rendering", WSCG 21(3)): every foam grain (kind 1, not clinging to a rock) adds its sprite coverage to an
    // R16F "FoamThickness" target with additive blending (FoamSprite_PS PSThickness), depth-tested against the
    // scene, never written. FoamSprites then reads it back (t3) and composites the foam layer as a whole.
    // The draw itself (pipeline, vertices, indices) belongs to FoamSpriteRenderPass::RecordThickness. Declares nothing while the composite is off.
    // Inserted right before "FoamSprites". DX12-only debt like the sprites.
    class FoamThicknessRenderPass : public IRenderPass
    {
    public:
        explicit FoamThicknessRenderPass(std::shared_ptr<FoamSpriteRenderPass> sprites);

        std::string_view Tag()      const override { return "FoamThickness"; }
        std::string_view PhaseTag() const override { return "Scene"; }
        void BuildRequirements(RenderPassRequirementBuilder& builder) const override;
        void Setup(RenderGraphBuilder& builder) const override;
        bool Execute(const RenderPassContextView& context) const override;

    private:
        std::shared_ptr<FoamSpriteRenderPass> m_sprites;
    };
}

// Same reason as the Foundation headers: the directive sits on
// SasamiEngine so that anything nested under it finds these names by enclosing-namespace lookup.
namespace SasamiEngine { using namespace Renderer; }
