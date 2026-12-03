#pragma once

#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"

namespace SasamiEngine::Renderer
{
    class PostProcessRenderPass : public IRenderPass
    {
    public:
        std::string_view Tag() const override { return "PostProcess"; }
        std::string_view PhaseTag() const override { return "PostProcess"; }
        void BuildRequirements(RenderPassRequirementBuilder& builder) const override;
        void Setup(RenderGraphBuilder& builder) const override;
        bool Execute(const RenderPassContextView& context) const override;

        // The temporal upscaler (run inside ToneMapSceneColor) reads SceneDepth too; the renderer sets
        // this each frame so the graph puts depth in PIXEL_SHADER_RESOURCE only while it runs.
        void SetReadsSceneDepth(bool reads) { m_readsSceneDepth = reads; }

    private:
        bool m_readsSceneDepth = false;
    };
}

// Same reason as the Foundation headers: the directive sits on
// SasamiEngine so that anything nested under it finds these names by enclosing-namespace lookup.
namespace SasamiEngine { using namespace Renderer; }
