#pragma once

#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Resources/RenderPipelineStateCache.h"
#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"

namespace SasamiEngine::inline Renderer
{
    // Draws static opaque geometry through the virtual-geometry cluster path
    // (amplification shader LOD selection + culling, mesh shader raster) into the
    // same GBuffer targets as OpaqueGBuffer. Runs after OpaqueGBuffer; enabled by
    // RenderPassExecutionPolicy::useMeshShader; the actual per-draw loop is
    // RenderPassExecutionServices::drawClusterItems (ClusterDrawSubmitter).
    class MeshShaderRenderPass : public IRenderPass
    {
    public:
        std::string_view Tag()      const override { return "MeshShader"; }
        std::string_view PhaseTag() const override { return "Scene"; }

        void BuildRequirements(RenderPassRequirementBuilder& builder) const override;
        void Setup(RenderGraphBuilder& builder) const override;
        bool Execute(const RenderPassContextView& context) const override;
    };
}
