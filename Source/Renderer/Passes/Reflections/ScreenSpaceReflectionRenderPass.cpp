#include "Renderer/Passes/Reflections/ScreenSpaceReflectionRenderPass.h"

#include "Common/Tools/DebugOutput.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"
#include "Renderer/RenderGraph/RenderGraph.h"
#include "Renderer/Resources/RenderPipelineStateCache.h"
#include "Renderer/Scene/Skybox.h"
#include "d3dx12.h"

#include <cstdint>

namespace SasamiEngine::Renderer
{
    namespace
    {
        // The state the graph imports the SSR scene-colour copy in, and therefore the state this
        // pass must both expect and leave it in.
        constexpr D3D12_RESOURCE_STATES kSceneColorCopyReadState =
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    }

    namespace
    {
        bool UsesScreenSpaceReflectionDebugView(RendererEnums::GBufferDebugView view)
        {
            return view == RendererEnums::GBufferDebugView::ReflectionRadiance ||
                   view == RendererEnums::GBufferDebugView::ReflectionAlpha;
        }
    }

    void ScreenSpaceReflectionRenderPass::BuildRequirements(RenderPassRequirementBuilder& builder) const
    {
        builder.RequireGraphicsBase();
        builder.RequireCameraPV();
        builder.RequireFrameCoordinator();
        builder.RequireFrame();
        builder.RequireSkybox();
    }

    void ScreenSpaceReflectionRenderPass::Setup(RenderGraphBuilder& builder) const
    {
        builder.Read("SceneDepth");
        builder.Read("GBufferNormal");
        builder.Read("GBufferMaterial");
        builder.Write("SceneColor");
        // Execute copies SceneColor into SSRSceneColorCopy and needs it in RENDER_TARGET going
        // in (matching the CopySceneColor barrier's source state); let the graph drive that
        // transition. It leaves SceneColor in RENDER_TARGET for
        // ScreenSpaceReflectionCompositeRenderPass to draw into next.
        builder.UseColorTarget("SceneColor");
        builder.Write("SSRSceneColorCopy");
        builder.Write("SSRReflection");
        builder.DependsOnPrevious();
    }

    bool ScreenSpaceReflectionRenderPass::Execute(const RenderPassContextView& context) const
    {
        if (!context.IsSatisfied()) {
            DebugLog("ScreenSpaceReflectionRenderPass::Execute: runtime context is invalid.\n");
            return false;
        }

        const RenderPassExecutionPolicy& policy = context.Policy();
        if (!policy.useScreenSpaceReflections ||
            policy.useSoftwareRayTracedReflections ||
            (policy.gBufferDebugView != RendererEnums::GBufferDebugView::FinalLit &&
             policy.gBufferDebugView != RendererEnums::GBufferDebugView::IndirectSpecular &&
             policy.gBufferDebugView != RendererEnums::GBufferDebugView::IndirectTotal &&
             !UsesScreenSpaceReflectionDebugView(policy.gBufferDebugView))) {
            return true;
        }

        const RenderPassFrameInputs& inputs = context.Inputs();
        CommandList* cmdList = inputs.execution.cmdList;
        RenderPipelineStateCache* pipelineStateCache = inputs.execution.pipelineStateCache;
        DescriptorHeap* srvHeap = inputs.execution.srvHeap;
        RendererFrameCoordinator* frameCoordinator = inputs.execution.frameCoordinator;
        RendererFrameCoordinator::FrameContext* frame = inputs.execution.frame;
        if (!cmdList || !pipelineStateCache || !srvHeap || !frameCoordinator || !frame ||
            !inputs.camera.invPv ||
            !inputs.ssr.sceneColorResource ||
            !inputs.ssr.sceneColorCopyResource ||
            !inputs.ssr.reflectionResource ||
            !inputs.gbuffer.depthResource ||
            !inputs.gbuffer.normalResource ||
            !inputs.gbuffer.materialResource ||
            inputs.ssr.sceneColorCopySrv.ptr == 0 ||
            inputs.ssr.reflectionSrv.ptr == 0 ||
            inputs.ssr.reflectionUav.ptr == 0 ||
            inputs.gbuffer.depthSrv.ptr == 0 ||
            inputs.gbuffer.normalSrv.ptr == 0 ||
            inputs.gbuffer.materialSrv.ptr == 0 ||
            inputs.lighting.lightCbGpu == 0) {
            return true;
        }

        const uint32_t width = policy.renderWidth;
        const uint32_t height = policy.renderHeight;
        if (width == 0u || height == 0u) {
            return true;
        }

        D3D12_RESOURCE_BARRIER preCopy[] = {
            CD3DX12_RESOURCE_BARRIER::Transition(inputs.ssr.sceneColorResource,
                                                 D3D12_RESOURCE_STATE_RENDER_TARGET,
                                                 D3D12_RESOURCE_STATE_COPY_SOURCE),
            // 0xC0, not 0x80: this texture is imported into the graph in the state the RHI
            // actually creates it in (NON_PIXEL|PIXEL), and the restore at the end of this pass
            // puts it back there. Naming PIXEL alone here was one of the two id=527 leftovers.
            CD3DX12_RESOURCE_BARRIER::Transition(inputs.ssr.sceneColorCopyResource,
                                                 kSceneColorCopyReadState,
                                                 D3D12_RESOURCE_STATE_COPY_DEST),
        };
        cmdList->ResourceBarrier(_countof(preCopy), preCopy);
        cmdList->Get()->CopyResource(inputs.ssr.sceneColorCopyResource, inputs.ssr.sceneColorResource);

        D3D12_RESOURCE_BARRIER toCompute[] = {
            CD3DX12_RESOURCE_BARRIER::Transition(inputs.ssr.sceneColorResource,
                                                 D3D12_RESOURCE_STATE_COPY_SOURCE,
                                                 D3D12_RESOURCE_STATE_RENDER_TARGET),
            CD3DX12_RESOURCE_BARRIER::Transition(inputs.ssr.sceneColorCopyResource,
                                                 D3D12_RESOURCE_STATE_COPY_DEST,
                                                 D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
            CD3DX12_RESOURCE_BARRIER::Transition(inputs.ssr.reflectionResource,
                                                 D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                 D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
            CD3DX12_RESOURCE_BARRIER::Transition(inputs.gbuffer.depthResource,
                                                 D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                 D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
            CD3DX12_RESOURCE_BARRIER::Transition(inputs.gbuffer.normalResource,
                                                 D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                 D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
            CD3DX12_RESOURCE_BARRIER::Transition(inputs.gbuffer.materialResource,
                                                 D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                 D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
        };
        cmdList->ResourceBarrier(_countof(toCompute), toCompute);

        const float screenParams[4] = {
            static_cast<float>(width),
            static_cast<float>(height),
            1.0f / static_cast<float>(width),
            1.0f / static_cast<float>(height),
        };
        const float traceParams0[4] = {
            policy.ssrMaxDistance,     // max trace distance in world units
            policy.ssrThickness,      // depth thickness in view-space units
            policy.ssrStepCount,      // max ray-march steps
            policy.ssrRoughnessCutoff, // roughness where SSR fully fades out
        };
        const float traceParams1[4] = {
            policy.ssrRefineSteps,   // binary refinement steps
            policy.ssrEdgeFade,      // screen edge fade width
            policy.ssrNormalOffset, // normal offset
            policy.ssrIntensity,    // reflection intensity
        };
        const float* cameraPosPtr = inputs.camera.pos;
        const float cameraPos[4] = {
            cameraPosPtr ? cameraPosPtr[0] : 0.0f,
            cameraPosPtr ? cameraPosPtr[1] : 0.0f,
            cameraPosPtr ? cameraPosPtr[2] : 0.0f,
            0.0f,
        };
        const float blurParams[4] = {
            policy.ssrRoughnessBlur, // hit-radiance blur cone scale; 0 = single tap
            0.0f,
            0.0f,
            0.0f,
        };
        const float iblParams[4] = {
            inputs.skybox->IsIblEnabled() ? 1.0f : 0.0f,
            policy.iblIntensity,
            inputs.skybox->GetIblPrefilterMaxMip(),
            // RP-3: with reflection probes, a miss is left to DeferredLighting (probe, then sky IBL).
            inputs.lighting.reflectionProbesActive ? 1.0f : 0.0f,
        };
        const RhiGpuAddress ssrCbGpu =
            frameCoordinator->PushCameraCB(*frame,
                                           inputs.camera.pv,
                                           inputs.camera.invPv,
                                           screenParams,
                                           traceParams0,
                                           traceParams1,
                                           cameraPos,
                                           blurParams,
                                           iblParams,
                                           nullptr);
        if (ssrCbGpu == 0) {
            return true;
        }

        cmdList->SetComputeRootSignature(pipelineStateCache->GetScreenSpaceReflectionRootSignature());
        cmdList->SetPipelineState(pipelineStateCache->GetScreenSpaceReflectionPipelineState());
        DescriptorHeap* heaps[] = { srvHeap };
        cmdList->SetDescriptorHeaps(1, heaps);
        cmdList->SetComputeRootDescriptorTable(0, inputs.gbuffer.depthSrv);
        cmdList->SetComputeRootDescriptorTable(1, inputs.gbuffer.normalSrv);
        cmdList->SetComputeRootDescriptorTable(2, inputs.gbuffer.materialSrv);
        cmdList->SetComputeRootDescriptorTable(3, inputs.ssr.sceneColorCopySrv);
        cmdList->SetComputeRootDescriptorTable(4, inputs.ssr.reflectionUav);
        cmdList->SetComputeRootConstantBufferView(5, ssrCbGpu);
        cmdList->SetComputeRootDescriptorTable(6, inputs.lighting.iblSrvTable);

#if defined(_DEBUG)
        DebugIncrementDispatchCount();
#endif
        cmdList->Dispatch((width + 7u) / 8u, (height + 7u) / 8u, 1u);

        D3D12_RESOURCE_BARRIER toComposite[] = {
            CD3DX12_RESOURCE_BARRIER::Transition(inputs.ssr.sceneColorCopyResource,
                                                 D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                                                 kSceneColorCopyReadState),
            CD3DX12_RESOURCE_BARRIER::Transition(inputs.ssr.reflectionResource,
                                                 D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                                                 D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE),
            CD3DX12_RESOURCE_BARRIER::Transition(inputs.gbuffer.depthResource,
                                                 D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                                                 D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE),
            CD3DX12_RESOURCE_BARRIER::Transition(inputs.gbuffer.normalResource,
                                                 D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                                                 D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE),
            CD3DX12_RESOURCE_BARRIER::Transition(inputs.gbuffer.materialResource,
                                                 D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                                                 D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE),
        };
        cmdList->ResourceBarrier(_countof(toComposite), toComposite);

        // SceneColor stays RENDER_TARGET here (never transitioned away above), matching the
        // state ScreenSpaceReflectionCompositeRenderPass::Setup's UseColorTarget("SceneColor")
        // expects on entry. SSRReflection/GBuffer normal/material are back in
        // PIXEL_SHADER_RESOURCE, matching what the composite pass's Read() declarations expect.
        return true;
    }
}
