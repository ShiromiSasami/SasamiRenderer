#include "Renderer/Passes/Geometry/DeferredDecalRenderPass.h"

#include "Common/Math/MathUtil.h"
#include "Common/Tools/DebugOutput.h"
#include "Renderer/RenderGraph/RenderGraph.h"
#include "Renderer/Resources/RenderPipelineStateCache.h"

#include <algorithm>
#include <cmath>

namespace SasamiEngine::Renderer
{
    void DeferredDecalRenderPass::BuildRequirements(RenderPassRequirementBuilder& builder) const
    {
        builder.RequireRhiGraphicsBase();
        builder.RequireSrvHeap();
        builder.RequireFrameCoordinator();
        builder.RequireFrame();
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
            const float cy = std::cos(d.yaw), sy = std::sin(d.yaw);
            const float cp = std::cos(d.pitch), sp = std::sin(d.pitch);
            // Yaw turns X / Z around world Y; pitch then tilts the projection axis (Y) toward Z.
            const float axisZYaw[3] = { sy, 0.0f, cy };
            const float axes[3][3] = {
                { cy, 0.0f, -sy },
                { sp * axisZYaw[0], cp, sp * axisZYaw[2] },
                { cp * axisZYaw[0], -sp, cp * axisZYaw[2] },
            };

            // Row vectors: world = local * decalToWorld (rows = scaled axes, then the position).
            float decalToWorld[16];
            for (int r = 0; r < 3; ++r) {
                for (int c = 0; c < 3; ++c) {
                    decalToWorld[r * 4 + c] = axes[r][c] * d.size[r];
                }
                decalToWorld[r * 4 + 3] = 0.0f;
            }
            decalToWorld[12] = d.position[0];
            decalToWorld[13] = d.position[1];
            decalToWorld[14] = d.position[2];
            decalToWorld[15] = 1.0f;
            float decalToClip[16];
            Common::Math::Mul4x4(decalToWorld, inputs.camera.pv, decalToClip);

            // local_i = dot(world - position, axis_i) / size_i
            float worldToDecal[3][4];
            for (int r = 0; r < 3; ++r) {
                const float inv = 1.0f / d.size[r];
                worldToDecal[r][0] = axes[r][0] * inv;
                worldToDecal[r][1] = axes[r][1] * inv;
                worldToDecal[r][2] = axes[r][2] * inv;
                worldToDecal[r][3] = -(axes[r][0] * d.position[0] + axes[r][1] * d.position[1] +
                                       axes[r][2] * d.position[2]) * inv;
            }
            const float color[4] = { d.color[0], d.color[1], d.color[2], d.opacity };
            const float material[4] = { d.roughness, d.metallic, d.normalStrength, static_cast<float>(d.shape) };

            const RhiGpuAddress cb = inputs.execution.frameCoordinator->PushCameraCB(
                *inputs.execution.frame, decalToClip, inputs.camera.invPv, color, material,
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
