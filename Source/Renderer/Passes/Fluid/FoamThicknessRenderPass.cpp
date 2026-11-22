#include "Renderer/Passes/Fluid/FoamThicknessRenderPass.h"

#include "Foundation/Tools/DebugOutput.h"
#include "Renderer/Passes/Fluid/FoamSpriteRenderPass.h"
#include "Renderer/RenderGraph/RenderGraph.h"

#include <utility>

namespace SasamiEngine::Render
{
    FoamThicknessRenderPass::FoamThicknessRenderPass(std::shared_ptr<FoamSpriteRenderPass> sprites)
        : m_sprites(std::move(sprites))
    {
    }

    void FoamThicknessRenderPass::BuildRequirements(RenderPassRequirementBuilder& builder) const
    {
        builder.RequireRhiGraphicsBase();
        builder.RequireCameraPV();
        builder.RequireFrameCoordinator();
        builder.RequireFrame();
    }

    void FoamThicknessRenderPass::Setup(RenderGraphBuilder& builder) const
    {
        if (m_sprites && m_sprites->GetThicknessSettings().enabled) {
            builder.Write("FoamThickness");
            builder.UseColorTarget("FoamThickness");
            builder.UseDepthTarget("SceneDepth");
        }
        builder.DependsOnPrevious();
    }

    bool FoamThicknessRenderPass::Execute(const RenderPassContextView& context) const
    {
        if (!m_sprites || !m_sprites->GetThicknessSettings().enabled) {
            return true;
        }
        if (!context.IsSatisfied()) {
            DebugLog("FoamThicknessRenderPass::Execute: runtime context is invalid.\n");
            return false;
        }
        return m_sprites->RecordThickness(context.Inputs());
    }
}
