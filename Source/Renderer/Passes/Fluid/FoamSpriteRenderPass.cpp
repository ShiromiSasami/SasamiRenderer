#define NOMINMAX
#include "Renderer/Passes/Fluid/FoamSpriteRenderPass.h"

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
    void FoamSpriteRenderPass::BuildRequirements(RenderPassRequirementBuilder& builder) const
    {
        builder.RequireRhiGraphicsBase();
        builder.RequireCameraPV();
        builder.RequireFrameCoordinator();
        builder.RequireFrame();
    }

    void FoamSpriteRenderPass::Setup(RenderGraphBuilder& builder) const
    {
        builder.Write("SceneColor");
        builder.UseColorTarget("SceneColor");
        builder.UseDepthTarget("SceneDepth");
        if (m_thickness.enabled) {
            builder.Read("FoamThickness");
        }
        builder.DependsOnPrevious();
    }

    bool FoamSpriteRenderPass::Execute(const RenderPassContextView& context) const
    {
        if (!m_initialized || m_liveGrains == 0 || !m_ring.Current().IsValid()) {
            return true;
        }
        if (!context.IsSatisfied()) {
            DebugLog("FoamSpriteRenderPass::Execute: runtime context is invalid.\n");
            return false;
        }
        return RecordGrains(context.Inputs(), m_pipelineBindable, true);
    }

    bool FoamSpriteRenderPass::RecordThickness(const RenderPassFrameInputs& inputs) const
    {
        if (!m_initialized || m_liveGrains == 0 || !m_ring.Current().IsValid() || !m_thicknessPipelineBindable.IsValid()) {
            return true;
        }
        return RecordGrains(inputs, m_thicknessPipelineBindable, false);
    }

    // Camera CB layout (FoamSprite_VS/PS):
    //   world[0] = thickness composite (enabled 0/1, sharpness k, midpoint t0, 0); the VS does not use world
    //   extra0 = camera position, w = skybox cubemap bound at t2 (water drops refract it)
    //   extra1 = sun direction (light to surface), sun intensity
    //   extra2 = sun colour
    bool FoamSpriteRenderPass::RecordGrains(const RenderPassFrameInputs& inputs, RhiPipelineHandle pipeline,
                                            bool bindThickness) const
    {
        auto* enc = inputs.execution.commandEncoder;
        enc->SetGraphicsPipelineLayout(m_pipelineLayoutBindable);
        enc->SetGraphicsPipeline(pipeline);
        enc->SetViewports(reinterpret_cast<const RhiViewport*>(inputs.execution.viewport), 1);
        enc->SetScissors(reinterpret_cast<const RhiRect*>(inputs.execution.scissorRect), 1);
        enc->SetPrimitiveTopology(RhiPrimitiveTopology::TriangleList);

        const float thicknessParams[16] = {
            m_thickness.enabled ? 1.0f : 0.0f, m_thickness.sharpness, m_thickness.midpoint, 0.0f,
            0,1,0,0,
            0,0,1,0,
            0,0,0,1,
        };
        // Same cubemap the Skybox pass drew (as OceanSurfaceRenderPass); without it the PS uses ProceduralSky.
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
        const float extra1[4] = { sunDirection[0], sunDirection[1], sunDirection[2], sunIntensity };
        const float extra2[4] = { sunColor[0], sunColor[1], sunColor[2], 0.0f };
        const RhiGpuAddress cameraCbGpu = inputs.execution.frameCoordinator->PushCameraCB(
            *inputs.execution.frame, inputs.camera.pv, thicknessParams, extra0, extra1, extra2);
        if (cameraCbGpu == 0) {
            DebugLog("FoamSpriteRenderPass::RecordGrains: PushCameraCB returned 0.\n");
            return false;
        }
        enc->SetGraphicsConstantBufferView(0, cameraCbGpu);
        if (hasSkybox) {
            enc->SetGraphicsDescriptorTable(1, { inputs.skybox->GetSkyboxSrv().ptr });
        }
        // PSMain declares t3, so it is always bound (a null SRV while the composite is off). Not in the thickness
        // pass itself, which renders into that texture and whose PS does not read it.
        if (bindThickness) {
            enc->SetGraphicsDescriptorTable(2, { inputs.foamThicknessSrv.ptr });
        }

        RhiVertexBufferBinding vertexBinding{};
        vertexBinding.buffer = m_ring.Current();
        vertexBinding.offsetInBytes = 0;
        vertexBinding.strideInBytes = sizeof(Vertex);
        vertexBinding.sizeInBytes = static_cast<uint32_t>(size_t(m_capacity) * 4 * sizeof(Vertex));
        enc->SetVertexBufferBindings(0, 1, &vertexBinding);
        enc->SetIndexBufferBinding(m_indexBinding);
        enc->DrawIndexed({ m_liveGrains * 6u, 1u, 0u, 0, 0u });
        return true;
    }

    bool FoamSpriteRenderPass::Initialize(IRHIDevice& device)
    {
        if (m_initialized) {
            return true;
        }
        if (!CreatePipeline(device)) {
            DebugLog("FoamSpriteRenderPass::Initialize: CreatePipeline failed.\n");
            return false;
        }
        m_initialized = true;
        return true;
    }

    bool FoamSpriteRenderPass::SetCapacity(IRHIDevice& device, uint32_t grainCapacity)
    {
        Release(device);
        if (grainCapacity == 0 || size_t(grainCapacity) * 4 * sizeof(Vertex) > UINT32_MAX) {
            return false;
        }
        // Zero-size quads at the origin; only the first liveGrains are drawn anyway.
        std::vector<Vertex> vertices(size_t(grainCapacity) * 4, Vertex{});
        // gpuCopy: Renderer::Render records the staging copies (RecordVertexCopies) before the frame's draws.
        if (!m_ring.Create(device, vertices.data(), vertices.size(), kVertexSlots, true)) {
            DebugLog("FoamSpriteRenderPass::SetCapacity: vertex ring creation failed.\n");
            return false;
        }
        std::vector<uint32_t> indices;
        indices.reserve(size_t(grainCapacity) * 6);
        for (uint32_t g = 0; g < grainCapacity; ++g) {
            const uint32_t b = g * 4;
            indices.insert(indices.end(), { b, b + 1, b + 2, b + 2, b + 1, b + 3 });
        }
        RhiBufferDesc desc{};
        desc.sizeInBytes = static_cast<uint64_t>(indices.size()) * sizeof(uint32_t);
        desc.strideInBytes = sizeof(uint32_t);
        desc.usage = RhiBufferUsageFlags::Index;
        desc.memoryUsage = RhiMemoryUsage::CpuToGpu;
        desc.initialState = RhiResourceState::Common;
        m_indexBuffer = device.CreateRhiBuffer(desc, indices.data());
        if (!m_indexBuffer.IsValid()) {
            DebugLog("FoamSpriteRenderPass::SetCapacity: index buffer creation failed.\n");
            m_ring.Release(device);
            return false;
        }
        m_indexBinding.buffer = m_indexBuffer;
        m_indexBinding.offsetInBytes = 0;
        m_indexBinding.sizeInBytes = static_cast<uint32_t>(desc.sizeInBytes);
        m_indexBinding.is32Bit = true;
        m_capacity = grainCapacity;
        m_liveGrains = 0;
        return true;
    }

    bool FoamSpriteRenderPass::Update(IRHIDevice& device, const Vertex* vertices, size_t vertexCount,
                                      uint32_t liveGrains, uint64_t frame)
    {
        if (m_capacity == 0 || vertexCount != size_t(m_capacity) * 4 || liveGrains > m_capacity) {
            return false;
        }
        if (!m_ring.Write(device, vertices, vertexCount, 0, size_t(liveGrains) * 4, frame)) {
            return false;
        }
        m_liveGrains = liveGrains;
        return true;
    }

    void FoamSpriteRenderPass::Release(IRHIDevice& device)
    {
        m_ring.Release(device);
        if (m_indexBuffer.IsValid()) {
            device.DestroyRhiResource(m_indexBuffer);
        }
        m_indexBuffer = {};
        m_indexBinding = {};
        m_capacity = 0;
        m_liveGrains = 0;
    }

    bool FoamSpriteRenderPass::CreatePipeline(IRHIDevice& device)
    {
        RhiBindingRangeDesc bindings[3]{};
        bindings[0].type = RhiBindingType::ConstantBuffer;
        bindings[0].visibility = RhiShaderStageFlags::All;
        bindings[0].baseRegister = 0; // b0 - camera CB
        bindings[0].inlineRootDescriptor = true;

        // t2 - the skybox cubemap, refracted and reflected by the water drops.
        bindings[1].type = RhiBindingType::ShaderResource;
        bindings[1].visibility = RhiShaderStageFlags::Pixel;
        bindings[1].baseRegister = 2;
        bindings[1].descriptorCount = 1;

        // t3 - summed foam coverage (FoamThicknessRenderPass).
        bindings[2].type = RhiBindingType::ShaderResource;
        bindings[2].visibility = RhiShaderStageFlags::Pixel;
        bindings[2].baseRegister = 3;
        bindings[2].descriptorCount = 1;

        RhiStaticSamplerDesc skySampler{};
        skySampler.visibility = RhiShaderStageFlags::Pixel;
        skySampler.shaderRegister = 0;
        skySampler.linearFilter = true;
        skySampler.clamp = true;

        RhiPipelineLayoutDesc layoutDesc{};
        layoutDesc.bindings = bindings;
        layoutDesc.bindingCount = static_cast<uint32_t>(std::size(bindings));
        layoutDesc.staticSamplers = &skySampler;
        layoutDesc.staticSamplerCount = 1u;
        layoutDesc.allowInputAssembler = true;
        m_pipelineLayout = device.CreateRhiPipelineLayout(layoutDesc);
        if (!m_pipelineLayout.IsValid()) {
            DebugLog("FoamSpriteRenderPass: CreateRhiPipelineLayout failed.\n");
            return false;
        }

        std::vector<uint8_t> vsBytecode;
        std::vector<uint8_t> psBytecode;
        std::vector<uint8_t> thicknessPsBytecode;
        std::string vsTarget, psTarget;
        ShaderCompilationService::ResolveEffectiveVsPsTargets(device.GetDevice(), "6_6", vsTarget, psTarget);
        if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc("FoamSpriteRenderPass", L"Fluid/FoamSprite_VS.hlsl", "VSMain", vsTarget.c_str(), vsBytecode)) {
            DebugLog("FoamSpriteRenderPass: VS compilation failed.\n");
            return false;
        }
        if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc("FoamSpriteRenderPass", L"Fluid/FoamSprite_PS.hlsl", "PSMain", psTarget.c_str(), psBytecode)) {
            DebugLog("FoamSpriteRenderPass: PS compilation failed.\n");
            return false;
        }
        if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc("FoamSpriteRenderPass", L"Fluid/FoamSprite_PS.hlsl", "PSThickness", psTarget.c_str(), thicknessPsBytecode)) {
            DebugLog("FoamSpriteRenderPass: thickness PS compilation failed.\n");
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

        // RhiFormat has no four-float vertex format, so color.rgb and color.w are two attributes
        // (color.w = packed rock normal of a clinging grain, TEXCOORD1).
        RhiVertexAttributeDesc vertexAttributes[5]{};
        vertexAttributes[0].semantic = "POSITION";
        vertexAttributes[0].format = RhiFormat::R32G32B32Float;
        vertexAttributes[0].offset = offsetof(Vertex, position);
        vertexAttributes[1].semantic = "NORMAL";
        vertexAttributes[1].format = RhiFormat::R32G32B32Float;
        vertexAttributes[1].offset = offsetof(Vertex, normal);
        vertexAttributes[2].semantic = "COLOR";
        vertexAttributes[2].format = RhiFormat::R32G32B32Float;
        vertexAttributes[2].offset = offsetof(Vertex, color);
        vertexAttributes[3].semantic = "TEXCOORD";
        vertexAttributes[3].format = RhiFormat::R32G32Float;
        vertexAttributes[3].offset = offsetof(Vertex, uv);
        vertexAttributes[4].semantic = "TEXCOORD";
        vertexAttributes[4].semanticIndex = 1;
        vertexAttributes[4].format = RhiFormat::R32Float;
        vertexAttributes[4].offset = static_cast<uint32_t>(offsetof(Vertex, color) + 3 * sizeof(float));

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
        pipelineDesc.raster.cullMode = RhiCullMode::None;
        pipelineDesc.depthStencil.depthTestEnabled = true;
        // Translucent sprites: tested against the scene (ocean included), never written.
        pipelineDesc.depthStencil.depthWriteEnabled = false;
        pipelineDesc.depthStencil.depthCompare = RhiCompareOp::GreaterEqual; // reverse-Z
        pipelineDesc.depthStencil.stencilEnabled = false;
        // Premultiplied: the PS outputs lit colour * coverage, so a sunlit rim can exceed its coverage.
        pipelineDesc.blend.alphaBlendEnabled = true;
        pipelineDesc.blend.premultipliedAlpha = true;
        pipelineDesc.colorFormats = &colorFormat;
        pipelineDesc.colorFormatCount = 1;
        pipelineDesc.depthStencilFormat = RhiFormat::D32Float;

        m_pipeline = device.CreateRhiGraphicsPipeline(pipelineDesc);
        if (!m_pipeline.IsValid()) {
            DebugLog("FoamSpriteRenderPass: CreateRhiGraphicsPipeline failed.\n");
            return false;
        }

        // Thickness: same geometry and depth test, foam coverage summed into R16F.
        shaders[1].bytecode = thicknessPsBytecode.data();
        shaders[1].bytecodeSize = thicknessPsBytecode.size();
        shaders[1].entryPoint = "PSThickness";
        const RhiFormat thicknessFormat = RhiFormat::R16Float;
        pipelineDesc.colorFormats = &thicknessFormat;
        pipelineDesc.blend.premultipliedAlpha = false;
        pipelineDesc.blend.additive = true;
        m_thicknessPipeline = device.CreateRhiGraphicsPipeline(pipelineDesc);
        if (!m_thicknessPipeline.IsValid()) {
            DebugLog("FoamSpriteRenderPass: thickness CreateRhiGraphicsPipeline failed.\n");
            return false;
        }

        m_pipelineLayoutBindable = device.GetBindablePipelineLayoutHandle(m_pipelineLayout);
        m_pipelineBindable = device.GetBindablePipelineHandle(m_pipeline);
        m_thicknessPipelineBindable = device.GetBindablePipelineHandle(m_thicknessPipeline);
        if (!m_pipelineLayoutBindable.IsValid() || !m_pipelineBindable.IsValid() || !m_thicknessPipelineBindable.IsValid()) {
            DebugLog("FoamSpriteRenderPass: failed to resolve bindable pipeline handles.\n");
            return false;
        }
        return true;
    }
}
