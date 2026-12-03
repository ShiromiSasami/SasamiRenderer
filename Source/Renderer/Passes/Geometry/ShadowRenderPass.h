#pragma once

#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Resources/RenderPipelineStateCache.h"
#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"
#include "Renderer/Scene/LightSystem.h"
#include "Renderer/Structures/RendererEnums.h"

#include <functional>

namespace SasamiEngine::Renderer
{
    namespace Scene { class Skybox; }
    using Scene::Skybox;

    class ShadowRenderPass : public IRenderPass
    {
    public:
        using DrawCallback = std::function<void(const LightSystem::ShadowPassContext& context)>;

        std::string_view Tag() const override { return "Shadow"; }
        std::string_view PhaseTag() const override { return "Shadow"; }
        void BuildRequirements(RenderPassRequirementBuilder& builder) const override;
        void Setup(RenderGraphBuilder& builder) const override;
        bool Execute(const RenderPassContextView& context) const override;

        void Execute(CommandList* cmdList,
                     LightSystem& lightSystem,
                     LightSystem::FrameResources& frameLight,
                     RenderPipelineStateCache& pipelineStateCache,
                     DescriptorHeap& srvHeap,
                     const float cameraPos[3],
                     const float cameraPV[16],
                     bool useSoftwareRayTracedDirectionalShadow,
                     float reflectionMode,
                     bool useTessellationPath,
                     bool vsmBlurEnabled,
                     bool iblEnabled,
                     float iblIntensity,
                     float iblPrefilterMaxMip,
                     bool hasDiffuseSh,
                     const float (*diffuseShCoefficients)[3],
                     RendererEnums::GBufferDebugView debugView,
                     uint32_t softwareRayTracedShadowMapSize,
                     uint32_t renderWidth,
                     uint32_t renderHeight,
                     const std::function<bool(const LightSystem::ShadowPassContext&)>& softwareShadowCallback,
                     const DrawCallback& drawCallback,
                     const DrawCallback& drawSkinnedCallback,
                     const DrawCallback& drawClusterCallback = {}) const;
    };
}

// Same reason as the Foundation headers: the directive sits on
// SasamiEngine so that anything nested under it finds these names by enclosing-namespace lookup.
namespace SasamiEngine { using namespace Renderer; }
