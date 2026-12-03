#pragma once

#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"

namespace SasamiEngine::Renderer
{
    // Snapshots SceneColor into TransmissionSceneColor right before UnderwaterRenderPass, which reads the scene
    // (ocean and foam included) and writes the fogged result back into SceneColor. Same copy as
    // FluidBackdropCopyRenderPass, under its own tag because a tag names one pass in the registry.
    // TransparentSceneColorCopyRenderPass overwrites the snapshot later in the frame, as it does for the fluid copy.
    class UnderwaterBackdropCopyRenderPass : public IRenderPass
    {
    public:
        std::string_view Tag() const override { return "UnderwaterBackdropCopy"; }
        std::string_view PhaseTag() const override { return "Scene"; }
        void BuildRequirements(RenderPassRequirementBuilder& builder) const override;
        void Setup(RenderGraphBuilder& builder) const override;
        bool Execute(const RenderPassContextView& context) const override;
    };
}

namespace SasamiEngine { using namespace Renderer; }
