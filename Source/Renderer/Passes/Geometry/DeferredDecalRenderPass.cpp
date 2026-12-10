#include "Renderer/Passes/Geometry/DeferredDecalRenderPass.h"

import Sasami.Common;
#include "Renderer/RenderGraph/RenderGraph.h"
#include "Renderer/Resources/RenderPipelineStateCache.h"

#include <algorithm>
#include <cmath>

namespace SasamiEngine::inline Renderer
{
    void DeferredDecalRenderPass::BuildRequirements(RenderPassRequirementBuilder& builder) const
    {
        builder.RequireRhiGraphicsBase();
        builder.RequireSrvHeap();
        builder.RequireFrameConstants();
        builder.RequireCameraPV();
        builder.RequireCameraPos();
    }

    void DeferredDecalRenderPass::Setup(RenderGraphBuilder& builder) const
    {
        // The pass stays in the sequence once inserted; while off or empty it claims no GBuffer access.
        if (!m_enabled || m_decals.empty()) {
            builder.DependsOnPrevious();
            return;
        }
        builder.Read("SceneDepth");
        builder.Write("GBufferAlbedo");
        builder.Write("GBufferNormal");
        builder.Write("GBufferMaterial");
        // Bound as SV_TARGET0..2 in this order (DeferredDecal_PS.hlsl); no depth target.
        builder.UseColorTarget("GBufferAlbedo");
        builder.UseColorTarget("GBufferNormal");
        builder.UseColorTarget("GBufferMaterial");
        builder.DependsOnPrevious();
    }

    bool DeferredDecalRenderPass::AddDecal(const DecalDesc& decal)
    {
        if (m_decals.size() >= kMaxDecals) {
            return false;
        }
        DecalDesc clamped = decal;
        for (float& s : clamped.size) {
            s = (std::max)(s, 0.001f); // the shader divides by the size through the world-to-decal rows
        }
        m_decals.push_back(clamped);
        return true;
    }

    bool DeferredDecalRenderPass::Execute(const RenderPassContextView& context) const
    {
        if (!m_enabled || m_decals.empty()) {
            return true;
        }
        if (!context.IsSatisfied()) {
            DebugLog("DeferredDecalRenderPass::Execute: runtime context is invalid.\n");
            return false;
        }

        const RenderPassFrameInputs& inputs = context.Inputs();
        if (inputs.gbuffer.depthSrv.ptr == 0 || inputs.camera.invPv == nullptr || inputs.camera.pos == nullptr) {
            return true; // nothing to project onto yet; same skip as AerialPerspectiveRenderPass
        }
        IRhiCommandEncoder* enc = inputs.execution.commandEncoder;
        RenderPipelineStateCache& pipelineStateCache = *inputs.execution.pipelineStateCache;
        PipelineState& pso = pipelineStateCache.GetDeferredDecalPipelineState();
        if (pso.Get() == nullptr) {
            return true; // only the DX12 pipeline cache builds it
        }

        enc->SetGraphicsPipelineLayout(pipelineStateCache.GetRootLayout());
        enc->SetViewports(reinterpret_cast<const RhiViewport*>(inputs.execution.viewport), 1);
        enc->SetScissors(reinterpret_cast<const RhiRect*>(inputs.execution.scissorRect), 1);
        enc->SetGraphicsPipeline(RenderPipelineStateCache::MakePipelineHandle(pso));
        enc->SetPrimitiveTopology(RhiPrimitiveTopology::TriangleList);
        enc->SetDescriptorHeap(RenderPipelineStateCache::MakeDescriptorHeapHandle(*inputs.execution.srvHeap));
        enc->SetGraphicsDescriptorTable(11, { inputs.gbuffer.depthSrv.ptr });

        const float* camPos = inputs.camera.pos;
        const float cameraPos[4] = { camPos[0], camPos[1], camPos[2], 0.0f };
        for (const DecalDesc& d : m_decals) {
            const DecalFrame frame = ComputeDecalFrame(d);
            float decalToClip[16];
            Common::Math::Mul4x4(frame.decalToWorld, inputs.camera.pv, decalToClip);
            const auto& worldToDecal = frame.worldToDecal;
            const float color[4] = { d.color[0], d.color[1], d.color[2], d.opacity };
            const float material[4] = { d.roughness, d.metallic, d.normalStrength, static_cast<float>(d.shape) };

            const RhiGpuAddress cb = inputs.execution.frameConstants->PushCameraCB(
                decalToClip, inputs.camera.invPv, color, material,
                worldToDecal[0], worldToDecal[1], worldToDecal[2], cameraPos);
            if (cb == 0) {
                DebugLog("DeferredDecalRenderPass::Execute: camera CB push failed.\n");
                return false;
            }
            enc->SetGraphicsConstantBufferView(2, cb);
            enc->Draw({ 36u, 1u, 0u, 0u });
        }
        return true;
    }
}
