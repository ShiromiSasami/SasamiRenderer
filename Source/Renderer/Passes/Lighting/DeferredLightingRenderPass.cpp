#include "Renderer/Passes/Lighting/DeferredLightingRenderPass.h"

#include <cstdio>

import Sasami.Common;
#include "Renderer/RenderGraph/RenderGraph.h"

namespace SasamiEngine::inline Renderer
{
    void DeferredLightingRenderPass::BuildRequirements(RenderPassRequirementBuilder& builder) const
    {
        builder.RequireRhiGraphicsBase();
        builder.RequireSrvHeap();
        builder.RequireFrameConstants();
    }

    void DeferredLightingRenderPass::Setup(RenderGraphBuilder& builder) const
    {
        builder.Read("ShadowMap");
        builder.Read("SceneDepth");
        builder.Read("GBufferAlbedo");
        builder.Read("GBufferNormal");
        builder.Read("GBufferMaterial");
        builder.Read("GBufferEmissive");
        builder.Read("GBufferSpecularWorkflow");
        builder.Read("SSAOBlur");
        builder.Read("SSAOTemporal");
        builder.Read("SSRReflection");
        builder.Read("SoftwareReflection");
        builder.Read("ContactShadow");   // only imported while the contact shadow mask is active
        builder.Read("LightmapScreen");  // only imported while `lightmap mode vis|irr` has a resolve to show
        // Spot/point/VSM shadow maps are owned by LightSystem/ShadowMapManager and are not
        // imported into the render graph, so they can't be declared here; they remain an
        // implicit dependency (known, tracked issue).
        builder.Write("SceneColor");
        builder.UseColorTarget("SceneColor");
        if (m_subsurfaceActive) {
            builder.Write("SubsurfaceDiffuse");
            builder.UseColorTarget("SubsurfaceDiffuse");
        }
        builder.DependsOnPrevious();
    }

    bool DeferredLightingRenderPass::Execute(const RenderPassContextView& context) const
    {
        if (!context.IsSatisfied()) {
            DebugLog("DeferredLightingRenderPass::Execute: runtime context is invalid.\n");
            return false;
        }

        const RenderPassExecutionPolicy& policy = context.Policy();

        const RenderPassFrameInputs& inputs = context.Inputs();
        IRhiCommandEncoder* enc = inputs.execution.commandEncoder;
        RenderPipelineStateCache& pipelineStateCache = *inputs.execution.pipelineStateCache;

        enc->SetGraphicsPipelineLayout(pipelineStateCache.GetDeferredLightingLayout());
        // The GI-V1 lighting-term views run the lighting PS itself, which returns only that term.
        const bool lightingPs = policy.gBufferDebugView == RendererEnums::GBufferDebugView::FinalLit ||
                                policy.gBufferDebugView == RendererEnums::GBufferDebugView::IndirectDiffuse ||
                                policy.gBufferDebugView == RendererEnums::GBufferDebugView::IndirectSpecular ||
                                policy.gBufferDebugView == RendererEnums::GBufferDebugView::DirectLighting ||
                                policy.gBufferDebugView == RendererEnums::GBufferDebugView::IndirectIrradiance ||
                                policy.gBufferDebugView == RendererEnums::GBufferDebugView::IndirectTotal;
        // The Renderer turns the subsurface split on only for the final lit view, so the two-target PSO
        // always matches the two targets Setup declared.
        enc->SetGraphicsPipeline(m_subsurfaceActive ? pipelineStateCache.GetDeferredLightingSubsurfacePipeline()
                                 : lightingPs       ? pipelineStateCache.GetDeferredLightingPipeline()
                                                    : pipelineStateCache.GetGBufferDebugPipeline());
        enc->SetViewports(reinterpret_cast<const RhiViewport*>(inputs.execution.viewport), 1);
        enc->SetScissors(reinterpret_cast<const RhiRect*>(inputs.execution.scissorRect), 1);
        enc->SetPrimitiveTopology(RhiPrimitiveTopology::TriangleList);

        enc->SetDescriptorHeap(RenderPipelineStateCache::MakeDescriptorHeapHandle(*inputs.execution.srvHeap));
        enc->SetGraphicsDescriptorTable(0,  { inputs.gbuffer.albedoSrv.ptr });
        enc->SetGraphicsDescriptorTable(1,  { inputs.gbuffer.normalSrv.ptr });
        enc->SetGraphicsDescriptorTable(2,  { inputs.gbuffer.materialSrv.ptr });
        enc->SetGraphicsDescriptorTable(3,  { inputs.gbuffer.emissiveSrv.ptr });
        enc->SetGraphicsDescriptorTable(4,  { inputs.shadow.shadowSrv.ptr });
        enc->SetGraphicsDescriptorTable(5,  { inputs.gbuffer.depthSrv.ptr });
        enc->SetGraphicsDescriptorTable(6,  { inputs.lighting.lightSrvTable.ptr });
        enc->SetGraphicsDescriptorTable(7,  { inputs.lighting.iblSrvTable.ptr });
        enc->SetGraphicsDescriptorTable(8,  { inputs.ao.screenSpaceAoSrv.ptr });
        enc->SetGraphicsDescriptorTable(9,  { inputs.reflectionSrv.ptr });
        enc->SetGraphicsDescriptorTable(10, { inputs.shadow.spotShadowSrv.ptr });
        enc->SetGraphicsDescriptorTable(11, { inputs.shadow.vsmSrv.ptr });
        enc->SetGraphicsDescriptorTable(12, { inputs.transparentBackfaceDistanceSrv.ptr });
        enc->SetGraphicsDescriptorTable(13, { inputs.gbuffer.specularWorkflowSrv.ptr });
        if (inputs.lighting.lightCbGpu != 0) {
            enc->SetGraphicsConstantBufferView(14, inputs.lighting.lightCbGpu);
        }
        if (inputs.lighting.giProbeGridCbGpu != 0) {
            enc->SetGraphicsConstantBufferView(15, inputs.lighting.giProbeGridCbGpu);
        }
        if (inputs.lighting.giProbeDataGpu != 0) {
            enc->SetGraphicsShaderResourceView(16, inputs.lighting.giProbeDataGpu);
        }
        enc->SetGraphicsDescriptorTable(17, { inputs.shadow.pointShadowSrv.ptr });
        enc->SetGraphicsDescriptorTable(18, { inputs.lighting.iblSpecularSrvTable.ptr });
        // b3 must always hold a valid CBV: WaterCaustics.hlsli reads its enable flag on every pixel.
        // PushCameraCB is the per-frame CB ring; mvp carries the 16 floats, the rest is padding.
        static const float kZero16[16] = {};
        static const float kZero4[4] = {};
        {
            const RhiGpuAddress waterCb = inputs.execution.frameConstants->PushCameraCB(
                inputs.lighting.waterCausticsConstants, kZero16, kZero4, kZero4, kZero4);
            if (waterCb == 0) {
                DebugLog("DeferredLightingRenderPass::Execute: water caustics CB push failed.\n");
                return false;
            }
            enc->SetGraphicsConstantBufferView(19, waterCb);
        }
        if (inputs.lighting.waterCausticsActive) {
            enc->SetGraphicsShaderResourceView(20, inputs.lighting.waterRippleGpu);
            enc->SetGraphicsShaderResourceView(21, inputs.lighting.waterHeightGpu);
        }
        // t21: the blurred contact shadow mask while active; otherwise any valid Texture2D (unread).
        enc->SetGraphicsDescriptorTable(22, { (inputs.contactShadow.active ? inputs.contactShadow.srv[2]
                                                                           : inputs.gbuffer.depthSrv).ptr });
        // RP-1/RP-2 reflection probes: t22 (a valid TextureCubeArray table always) and b4
        // (ReflectionProbeConstantRing; count 0 = off).
        enc->SetGraphicsDescriptorTable(23, { inputs.lighting.reflectionProbeSrvTable.ptr });
        if (inputs.lighting.reflectionProbeCb == 0) {
            DebugLog("DeferredLightingRenderPass::Execute: reflection probe CB missing.\n");
            return false;
        }
        enc->SetGraphicsConstantBufferView(24, inputs.lighting.reflectionProbeCb);
        // t23: SWRT ReSTIR DI result, read only while LightCB lightCounts[3] bit 8 is set; otherwise any
        // valid Texture2D (unread).
        enc->SetGraphicsDescriptorTable(25, { (inputs.restirLightingSrv.ptr != 0 ? inputs.restirLightingSrv
                                                                                 : inputs.gbuffer.depthSrv).ptr });
        // t24: SWRT ReSTIR GI indirect diffuse, read only while bit 32 is set; same fallback.
        enc->SetGraphicsDescriptorTable(26, { (inputs.restirGISrv.ptr != 0 ? inputs.restirGISrv
                                                                           : inputs.gbuffer.depthSrv).ptr });
        // t25 / t26: LTC area lights and tables, read only while LightCB u_areaLightParams.x > 0 (LightSystem
        // writes 0 when either buffer is missing).
        if (inputs.lighting.areaLightGpu != 0) {
            enc->SetGraphicsShaderResourceView(27, inputs.lighting.areaLightGpu);
        }
        if (inputs.lighting.ltcTableGpu != 0) {
            enc->SetGraphicsShaderResourceView(28, inputs.lighting.ltcTableGpu);
        }
        // t27: IES profiles, read only for lights with an IES slot (LightSystem hands out none without the buffer).
        if (inputs.lighting.iesProfileGpu != 0) {
            enc->SetGraphicsShaderResourceView(29, inputs.lighting.iesProfileGpu);
        }
        // t28: Lightmap L2 screen resolve, read only while LightCB lightCounts[3] bit 128 or 256 is set.
        enc->SetGraphicsDescriptorTable(30, { (inputs.lightmapScreenSrv.ptr != 0 ? inputs.lightmapScreenSrv
                                                                                 : inputs.gbuffer.depthSrv).ptr });
        enc->Draw({ 3u, 1u, 0u, 0u });
        return true;
    }
}
