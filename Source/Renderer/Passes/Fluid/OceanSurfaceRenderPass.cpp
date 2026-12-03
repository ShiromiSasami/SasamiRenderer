#define NOMINMAX
#include "Renderer/Passes/Fluid/OceanSurfaceRenderPass.h"

#include "Common/Math/MathUtil.h"
#include "Common/Tools/DebugOutput.h"
#include "Renderer/RenderGraph/RenderGraph.h"
#include "Renderer/Resources/ShaderCompilationService.h"
#include "Renderer/Scene/LightSystem.h"
#include "Renderer/Scene/Skybox.h"

#include <iterator>
#include <string>
#include <vector>

namespace SasamiEngine::Renderer
{
    void OceanSurfaceRenderPass::BuildRequirements(RenderPassRequirementBuilder& builder) const
    {
        builder.RequireRhiGraphicsBase();
        builder.RequireCameraPV();
        builder.RequireFrameCoordinator();
        builder.RequireFrame();
    }

    void OceanSurfaceRenderPass::Setup(RenderGraphBuilder& builder) const
    {
        builder.Write("SceneColor");
        builder.UseColorTarget("SceneColor");
        builder.UseDepthTarget("SceneDepth");
        builder.DependsOnPrevious();
    }

    // Camera CB layout (OceanSurface_VS/PS):
    //   extra0 = camera position, skybox cubemap bound (0/1)
    //   extra1 = sun direction (light to surface), sun intensity
    //   extra2 = sun colour, glint roughness
    //   extra3 = backdrop bound (0/1), refraction strength, viewport width, viewport height
    //   extra4 = absorption rgb, foam brightness
    //   extra5 = deep-water scatter colour, crest back-light strength
    //   extra6 = foam colour, shore fade depth
    //   world  = ripple params (the VS ignores it): row0 = active, patch size, strength, slope variance;
    //            row1 = second-tap scale, second-tap weight, field resolution, 0
    //            row2 = underside mode, depth scattering on, HG g, max in-water path (m)
    //            row3 = scattering sigma_s rgb (1/m), 0
    bool OceanSurfaceRenderPass::Execute(const RenderPassContextView& context) const
    {
        if (!m_initialized || m_indexCount == 0 || !m_ring.Current().IsValid()) {
            return true;
        }
        if (!context.IsSatisfied()) {
            DebugLog("OceanSurfaceRenderPass::Execute: runtime context is invalid.\n");
            return false;
        }

        const RenderPassFrameInputs& inputs = context.Inputs();
        auto* enc = inputs.execution.commandEncoder;

        enc->SetGraphicsPipelineLayout(m_pipelineLayoutBindable);
        enc->SetGraphicsPipeline(m_pipelineBindable);
        enc->SetViewports(reinterpret_cast<const RhiViewport*>(inputs.execution.viewport), 1);
        enc->SetScissors(reinterpret_cast<const RhiRect*>(inputs.execution.scissorRect), 1);
        enc->SetPrimitiveTopology(RhiPrimitiveTopology::TriangleList);

        const OceanRippleParams& rp = m_rippleParams;
        const bool ripplesActive = rp.enabled && m_rippleResolution != 0 && m_rippleAddresses[m_rippleCurrent] != 0;
        const float rippleCb[16] = {
            ripplesActive ? 1.0f : 0.0f, rp.patchSize, rp.strength, rp.slopeVariance,
            rp.secondScale, rp.secondWeight, static_cast<float>(m_rippleResolution), 0.0f,
            m_shading.undersideWindow ? 1.0f : 0.0f,                     // [2].x underside mode (4g-2)
            m_shading.depthScattering ? 1.0f : 0.0f, m_shading.phaseG, m_shading.maxPath,
            m_shading.scattering[0], m_shading.scattering[1], m_shading.scattering[2], 0.0f,
        };
        // Reflect the cubemap the Skybox pass drew, so sky and reflection agree; without it the shader falls
        // back to the analytic ProceduralSky colour.
        const bool hasSkybox = inputs.skybox != nullptr && inputs.skybox->IsSkyboxTextureUploaded() &&
                               inputs.skybox->GetSkyboxSrv().ptr != 0;
        const float* cameraPos = inputs.camera.pos;
        const float extra0[4] = {
            cameraPos ? cameraPos[0] : 0.0f,
            cameraPos ? cameraPos[1] : 0.0f,
            cameraPos ? cameraPos[2] : 0.0f,
            hasSkybox ? 1.0f : 0.0f,
        };
        float sunDirection[3] = { 0.0f, -1.0f, 0.0f };
        float sunColor[3] = { 1.0f, 1.0f, 1.0f };
        float sunIntensity = 1.0f;
        if (inputs.lighting.lightSystem != nullptr) {
            const RenderDirectionalLight light = inputs.lighting.lightSystem->GetDirectionalLightSettings();
            Math::DirectionFromYawPitch(light.yaw, light.pitch, sunDirection);
            sunColor[0] = light.color[0];
            sunColor[1] = light.color[1];
            sunColor[2] = light.color[2];
            sunIntensity = light.intensity;
        }
        const bool hasBackdrop = inputs.transmissionSceneColorSrv.ptr != 0;
        const float viewportWidth = (inputs.execution.viewport != nullptr)
            ? static_cast<float>(inputs.execution.viewport->Width) : 1.0f;
        const float viewportHeight = (inputs.execution.viewport != nullptr)
            ? static_cast<float>(inputs.execution.viewport->Height) : 1.0f;
        const OceanSurfaceShading& s = m_shading;
        const float extra1[4] = { sunDirection[0], sunDirection[1], sunDirection[2], sunIntensity };
        const float extra2[4] = { sunColor[0], sunColor[1], sunColor[2], s.roughness };
        const float extra3[4] = { hasBackdrop ? 1.0f : 0.0f, s.refractionStrength, viewportWidth, viewportHeight };
        const float extra4[4] = { s.absorption[0], s.absorption[1], s.absorption[2], s.foamBrightness };
        const float extra5[4] = { s.scatterColor[0], s.scatterColor[1], s.scatterColor[2], s.sssStrength };
        const float extra6[4] = { s.foamColor[0], s.foamColor[1], s.foamColor[2], s.shoreFadeDepth };

        const RhiGpuAddress cameraCbGpu = inputs.execution.frameCoordinator->PushCameraCB(
            *inputs.execution.frame, inputs.camera.pv, rippleCb, extra0, extra1, extra2, extra3, extra4, extra5, extra6);
        if (cameraCbGpu == 0) {
            DebugLog("OceanSurfaceRenderPass::Execute: PushCameraCB returned 0.\n");
            return false;
        }
        enc->SetGraphicsConstantBufferView(0, cameraCbGpu);
        // Without the snapshot the shader skips refraction and the shore fade (extra3.x = 0).
        if (hasBackdrop) {
            enc->SetGraphicsDescriptorTable(1, { inputs.transmissionSceneColorSrv.ptr });
        }
        if (hasSkybox) {
            enc->SetGraphicsDescriptorTable(2, { inputs.skybox->GetSkyboxSrv().ptr });
        }
        // t3 is read only when rippleCb[0] = 1.
        if (ripplesActive) {
            enc->SetGraphicsShaderResourceView(3, m_rippleAddresses[m_rippleCurrent]);
        }

        RhiVertexBufferBinding vertexBinding{};
        vertexBinding.buffer = m_ring.Current();
        vertexBinding.offsetInBytes = 0;
        vertexBinding.strideInBytes = sizeof(Vertex);
        vertexBinding.sizeInBytes = static_cast<uint32_t>(m_vertexCount * sizeof(Vertex));
        enc->SetVertexBufferBindings(0, 1, &vertexBinding);
        enc->SetIndexBufferBinding(m_indexBinding);
        enc->DrawIndexed({ m_indexCount, 1u, 0u, 0, 0u });
        return true;
    }

    bool OceanSurfaceRenderPass::Initialize(IRHIDevice& device)
    {
        if (m_initialized) {
            return true;
        }
        if (!CreatePipeline(device)) {
            DebugLog("OceanSurfaceRenderPass::Initialize: CreatePipeline failed.\n");
            return false;
        }
        m_initialized = true;
        return true;
    }

    bool OceanSurfaceRenderPass::SetMesh(IRHIDevice& device, const Vertex* vertices, size_t vertexCount,
                                         const uint32_t* indices, size_t indexCount)
    {
        ReleaseMesh(device);
        if (!vertices || vertexCount == 0 || !indices || indexCount == 0 ||
            vertexCount * sizeof(Vertex) > UINT32_MAX || indexCount * sizeof(uint32_t) > UINT32_MAX) {
            return false;
        }
        // gpuCopy: Renderer::Render records the staging copies (RecordVertexCopies) before the frame's draws.
        if (!m_ring.Create(device, vertices, vertexCount, kVertexSlots, true)) {
            DebugLog("OceanSurfaceRenderPass::SetMesh: vertex ring creation failed.\n");
            return false;
        }
        const uint64_t indexBytes = static_cast<uint64_t>(indexCount) * sizeof(uint32_t);
        RhiBufferDesc desc{};
        desc.sizeInBytes = indexBytes;
        desc.strideInBytes = sizeof(uint32_t);
        desc.usage = RhiBufferUsageFlags::Index;
        desc.memoryUsage = RhiMemoryUsage::CpuToGpu;
        desc.initialState = RhiResourceState::Common;
        m_indexBuffer = device.CreateRhiBuffer(desc, indices);
        if (!m_indexBuffer.IsValid()) {
            DebugLog("OceanSurfaceRenderPass::SetMesh: index buffer creation failed.\n");
            m_ring.Release(device);
            return false;
        }
        m_indexBinding.buffer = m_indexBuffer;
        m_indexBinding.offsetInBytes = 0;
        m_indexBinding.sizeInBytes = static_cast<uint32_t>(indexBytes);
        m_indexBinding.is32Bit = true;
        m_indexCount = static_cast<uint32_t>(indexCount);
        m_vertexCount = vertexCount;
        return true;
    }

    bool OceanSurfaceRenderPass::UpdateVertices(IRHIDevice& device, const Vertex* vertices, size_t vertexCount,
                                                uint64_t frame)
    {
        if (m_indexCount == 0 || vertexCount != m_vertexCount) {
            return false;
        }
        return m_ring.Write(device, vertices, vertexCount, 0, vertexCount, frame);
    }

    bool OceanSurfaceRenderPass::UpdateRipples(IRHIDevice& device, const float* slopes, uint32_t resolution,
                                               uint64_t frame)
    {
        if (!slopes || resolution == 0 || (resolution & (resolution - 1)) != 0) {
            return false;
        }
        const uint64_t bytes = static_cast<uint64_t>(resolution) * resolution * sizeof(float) * 2;
        if (resolution != m_rippleResolution) {
            // Slots still in flight may be read by the GPU; wait before replacing them.
            device.WaitForRhiIdle();
            ReleaseRipples(device);
            RhiBufferDesc desc{};
            desc.sizeInBytes = bytes;
            desc.strideInBytes = sizeof(float) * 2;
            desc.usage = RhiBufferUsageFlags::ShaderResource | RhiBufferUsageFlags::Structured;
            desc.memoryUsage = RhiMemoryUsage::CpuToGpu;
            desc.initialState = RhiResourceState::ShaderResource;
            for (uint32_t i = 0; i < kVertexSlots; ++i) {
                m_rippleSlots[i] = device.CreateRhiBuffer(desc, slopes);
                m_rippleAddresses[i] = m_rippleSlots[i].IsValid() ? device.GetRhiBufferGpuAddress(m_rippleSlots[i]) : 0;
                if (m_rippleAddresses[i] == 0) {
                    DebugLog("OceanSurfaceRenderPass::UpdateRipples: slope buffer creation failed.\n");
                    ReleaseRipples(device);
                    return false;
                }
            }
            m_rippleResolution = resolution;
        }
        // Same ring rule as DynamicVertexRing: a second write within one frame rewrites the current slot.
        const uint32_t target = (m_rippleWritten && frame == m_rippleLastFrame)
            ? m_rippleCurrent : (m_rippleCurrent + 1) % kVertexSlots;
        if (!device.UpdateRhiBuffer(m_rippleSlots[target], 0, slopes, bytes)) {
            return false;
        }
        m_rippleCurrent = target;
        m_rippleLastFrame = frame;
        m_rippleWritten = true;
        return true;
    }

    void OceanSurfaceRenderPass::ReleaseRipples(IRHIDevice& device)
    {
        for (uint32_t i = 0; i < kVertexSlots; ++i) {
            if (m_rippleSlots[i].IsValid()) {
                device.DestroyRhiResource(m_rippleSlots[i]);
            }
            m_rippleSlots[i] = {};
            m_rippleAddresses[i] = 0;
        }
        m_rippleResolution = 0;
        m_rippleCurrent = 0;
        m_rippleWritten = false;
    }

    void OceanSurfaceRenderPass::ReleaseMesh(IRHIDevice& device)
    {
        m_ring.Release(device);
        if (m_indexBuffer.IsValid()) {
            device.DestroyRhiResource(m_indexBuffer);
        }
        m_indexBuffer = {};
        m_indexBinding = {};
        m_indexCount = 0;
        m_vertexCount = 0;
    }

    bool OceanSurfaceRenderPass::CreatePipeline(IRHIDevice& device)
    {
        RhiBindingRangeDesc bindings[4]{};
        bindings[0].type = RhiBindingType::ConstantBuffer;
        bindings[0].visibility = RhiShaderStageFlags::All;
        bindings[0].baseRegister = 0; // b0 - camera CB
        bindings[0].inlineRootDescriptor = true;

        // t1 - the scene behind the water (descriptor table: a texture cannot be an inline root SRV).
        bindings[1].type = RhiBindingType::ShaderResource;
        bindings[1].visibility = RhiShaderStageFlags::Pixel;
        bindings[1].baseRegister = 1;
        bindings[1].descriptorCount = 1;

        // t2 - the skybox cubemap, for the reflection.
        bindings[2].type = RhiBindingType::ShaderResource;
        bindings[2].visibility = RhiShaderStageFlags::Pixel;
        bindings[2].baseRegister = 2;
        bindings[2].descriptorCount = 1;

        // t3 - ripple slope field (float2 structured buffer), inline root SRV.
        bindings[3].type = RhiBindingType::ShaderResource;
        bindings[3].visibility = RhiShaderStageFlags::Pixel;
        bindings[3].baseRegister = 3;
        bindings[3].inlineRootDescriptor = true;

        // s0 - clamped, so a refraction offset at the screen edge does not wrap to the other side.
        RhiStaticSamplerDesc backdropSampler{};
        backdropSampler.visibility = RhiShaderStageFlags::Pixel;
        backdropSampler.shaderRegister = 0;
        backdropSampler.linearFilter = true;
        backdropSampler.clamp = true;

        RhiPipelineLayoutDesc layoutDesc{};
        layoutDesc.bindings = bindings;
        layoutDesc.bindingCount = static_cast<uint32_t>(std::size(bindings));
        layoutDesc.staticSamplers = &backdropSampler;
        layoutDesc.staticSamplerCount = 1u;
        layoutDesc.allowInputAssembler = true;
        m_pipelineLayout = device.CreateRhiPipelineLayout(layoutDesc);
        if (!m_pipelineLayout.IsValid()) {
            DebugLog("OceanSurfaceRenderPass: CreateRhiPipelineLayout failed.\n");
            return false;
        }

        std::vector<uint8_t> vsBytecode;
        std::vector<uint8_t> psBytecode;
        std::string vsTarget, psTarget;
        ShaderCompilationService::ResolveEffectiveVsPsTargets(device.GetDevice(), "6_6", vsTarget, psTarget);
        if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc("OceanSurfaceRenderPass", L"Fluid/OceanSurface_VS.hlsl", "VSMain", vsTarget.c_str(), vsBytecode)) {
            DebugLog("OceanSurfaceRenderPass: VS compilation failed.\n");
            return false;
        }
        if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc("OceanSurfaceRenderPass", L"Fluid/OceanSurface_PS.hlsl", "PSMain", psTarget.c_str(), psBytecode)) {
            DebugLog("OceanSurfaceRenderPass: PS compilation failed.\n");
            return false;
        }

        RhiShaderModuleDesc shaders[2]{};
        shaders[0].bytecode = vsBytecode.data();
        shaders[0].bytecodeSize = vsBytecode.size();
        shaders[0].entryPoint = "VSMain";
        shaders[0].stage = RhiShaderStageFlags::Vertex;
        shaders[1].bytecode = psBytecode.data();
        shaders[1].bytecodeSize = psBytecode.size();
        shaders[1].entryPoint = "PSMain";
        shaders[1].stage = RhiShaderStageFlags::Pixel;

        RhiVertexBindingDesc vertexBinding{};
        vertexBinding.binding = 0;
        vertexBinding.stride = sizeof(Vertex);
        vertexBinding.inputRate = RhiInputRate::PerVertex;

        // Only the rgb of Vertex::color is read: RhiFormat has no four-float vertex format.
        RhiVertexAttributeDesc vertexAttributes[3]{};
        vertexAttributes[0].semantic = "POSITION";
        vertexAttributes[0].format = RhiFormat::R32G32B32Float;
        vertexAttributes[0].offset = offsetof(Vertex, position);
        vertexAttributes[1].semantic = "NORMAL";
        vertexAttributes[1].format = RhiFormat::R32G32B32Float;
        vertexAttributes[1].offset = offsetof(Vertex, normal);
        vertexAttributes[2].semantic = "COLOR";
        vertexAttributes[2].format = RhiFormat::R32G32B32Float;
        vertexAttributes[2].offset = offsetof(Vertex, color);

        const RhiFormat colorFormat = RhiFormat::R16G16B16A16Float; // SceneColor is HDR
        RhiGraphicsPipelineDesc pipelineDesc{};
        pipelineDesc.layout = m_pipelineLayout;
        pipelineDesc.shaders = shaders;
        pipelineDesc.shaderCount = static_cast<uint32_t>(std::size(shaders));
        pipelineDesc.vertexBindings = &vertexBinding;
        pipelineDesc.vertexBindingCount = 1;
        pipelineDesc.vertexAttributes = vertexAttributes;
        pipelineDesc.vertexAttributeCount = static_cast<uint32_t>(std::size(vertexAttributes));
        pipelineDesc.topology = RhiPrimitiveTopology::TriangleList;
        // Steep wave faces can turn away from a low camera; the PS flips the normal of a back face.
        pipelineDesc.raster.cullMode = RhiCullMode::None;
        pipelineDesc.depthStencil.depthTestEnabled = true;
        pipelineDesc.depthStencil.depthWriteEnabled = true;
        pipelineDesc.depthStencil.depthCompare = RhiCompareOp::GreaterEqual; // reverse-Z
        pipelineDesc.depthStencil.stencilEnabled = false;
        pipelineDesc.colorFormats = &colorFormat;
        pipelineDesc.colorFormatCount = 1;
        pipelineDesc.depthStencilFormat = RhiFormat::D32Float;

        m_pipeline = device.CreateRhiGraphicsPipeline(pipelineDesc);
        if (!m_pipeline.IsValid()) {
            DebugLog("OceanSurfaceRenderPass: CreateRhiGraphicsPipeline failed.\n");
            return false;
        }
        m_pipelineLayoutBindable = device.GetBindablePipelineLayoutHandle(m_pipelineLayout);
        m_pipelineBindable = device.GetBindablePipelineHandle(m_pipeline);
        if (!m_pipelineLayoutBindable.IsValid() || !m_pipelineBindable.IsValid()) {
            DebugLog("OceanSurfaceRenderPass: failed to resolve bindable pipeline handles.\n");
            return false;
        }
        return true;
    }
}
