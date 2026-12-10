#include "Renderer/VirtualShadow/VirtualShadowRenderPass.h"

import Sasami.Common;
#include "Renderer/RenderGraph/RenderGraph.h"
#include "Renderer/Resources/RenderPipelineStateCache.h"

#include <cstring>

namespace SasamiEngine::inline Renderer::VirtualShadow
{
    void VirtualShadowRenderPass::BuildRequirements(RenderPassRequirementBuilder& builder) const
    {
        builder.RequireRhiGraphicsBase();
        builder.RequireSrvHeap();
        builder.RequireLightSystem();
        builder.RequireCameraPos();
        builder.RequireDrawShadowItems();
    }

    void VirtualShadowRenderPass::Setup(RenderGraphBuilder& builder) const
    {
        if (m_enabled) {
            builder.Read("SceneDepth");
        }
        builder.DependsOnPrevious();
    }

    bool VirtualShadowRenderPass::Execute(const RenderPassContextView& context) const
    {
        if (!m_enabled || !m_frameRenderer.IsInitialized()) {
            return true;
        }
        if (!context.IsSatisfied()) {
            DebugLog("VirtualShadowRenderPass::Execute: runtime context is invalid.\n");
            return false;
        }
        const RenderPassFrameInputs& inputs = context.Inputs();
        if (inputs.camera.invPv == nullptr || inputs.camera.proj == nullptr || inputs.gbuffer.depthSrv.ptr == 0) {
            return true;
        }
        IRhiCommandEncoder& enc = *inputs.execution.commandEncoder;
        const Viewport& viewport = *inputs.execution.viewport;

        const auto light =inputs.lighting.lightSystem->GetDirectionalLightSettings();
        float lightForward[3] = {};
        Common::Math::DirectionFromYawPitch(light.yaw, light.pitch, lightForward);
        float tanHalfFovX = 0.0f;
        float tanHalfFovY = 0.0f;
        Common::Math::PerspectiveTanHalfFov(inputs.camera.proj, tanHalfFovX, tanHalfFovY);

        VirtualShadowFrameInput frameInput{};
        frameInput.sceneDepthSrv = { inputs.gbuffer.depthSrv.ptr };
        frameInput.width = static_cast<uint32_t>(viewport.Width);
        frameInput.height = static_cast<uint32_t>(viewport.Height);
        frameInput.invViewProjection = inputs.camera.invPv;
        frameInput.cameraPos = inputs.camera.pos;
        frameInput.lightForward = lightForward;
        frameInput.pixelAngle = 2.0f * tanHalfFovY / viewport.Height;

        const auto& drawShadowItems = context.Services().drawShadowItems;
        const uint32_t levelCount = static_cast<uint32_t>(m_frameRenderer.Settings().LevelCount());
        const auto drawCasters = [&](uint32_t levelIndex, const float viewProjection[16]) {
            LightSystem::ShadowPassContext shadowContext{};
            std::memcpy(shadowContext.lightViewProjection, viewProjection, sizeof(shadowContext.lightViewProjection));
            shadowContext.cascadeCount = levelCount;
            shadowContext.activeCascadeIndex = levelIndex;
            shadowContext.allowAlphaMaskPipeline = false;   // keeps the VSM pipeline bound
            drawShadowItems(shadowContext);
        };

        // The scene depth SRV is a table in the shader-visible heap.
        enc.SetDescriptorHeap(RenderPipelineStateCache::MakeDescriptorHeapHandle(*inputs.execution.srvHeap));
        const bool recorded = m_frameRenderer.Record(enc, frameInput, drawCasters);
        // Record leaves the 16384^2 virtual viewport bound.
        enc.SetViewports(reinterpret_cast<const RhiViewport*>(inputs.execution.viewport), 1);
        enc.SetScissors(reinterpret_cast<const RhiRect*>(inputs.execution.scissorRect), 1);
        if (!recorded) {
            DebugLog("VirtualShadowRenderPass::Execute: frame record failed.\n");
        }
        return true;
    }
}
