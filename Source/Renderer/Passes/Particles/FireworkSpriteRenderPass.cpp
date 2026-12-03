#include "Renderer/Passes/Particles/FireworkSpriteRenderPass.h"

#include "Common/Tools/DebugOutput.h"
#include "Renderer/RenderGraph/RenderGraph.h"
#include "Renderer/Resources/ShaderCompilationService.h"

#include <iterator>
#include <string>
#include <vector>

namespace SasamiEngine::Renderer
{
    void FireworkSpriteRenderPass::BuildRequirements(RenderPassRequirementBuilder& builder) const
    {
        builder.RequireRhiGraphicsBase();
        builder.RequireCameraPV();
        builder.RequireFrameConstants();
    }

    void FireworkSpriteRenderPass::Setup(RenderGraphBuilder& builder) const
    {
        builder.Write("SceneColor");
        builder.UseColorTarget("SceneColor");
        builder.UseDepthTarget("SceneDepth");
        builder.DependsOnPrevious();
    }

    // Camera CB (FireworkSprite_VS): viewProj, world unused, extra0 = camera position.
    bool FireworkSpriteRenderPass::Execute(const RenderPassContextView& context) const
    {
        if (!m_initialized || m_liveStars == 0 || !m_ring.Current().IsValid()) {
            return true;
        }
        if (!context.IsSatisfied()) {
            DebugLog("FireworkSpriteRenderPass::Execute: runtime context is invalid.\n");
            return false;
        }
        const RenderPassFrameInputs& inputs = context.Inputs();
        auto* enc = inputs.execution.commandEncoder;
        enc->SetGraphicsPipelineLayout(m_pipelineLayoutBindable);
        enc->SetGraphicsPipeline(m_pipelineBindable);
        enc->SetViewports(reinterpret_cast<const RhiViewport*>(inputs.execution.viewport), 1);
        enc->SetScissors(reinterpret_cast<const RhiRect*>(inputs.execution.scissorRect), 1);
        enc->SetPrimitiveTopology(RhiPrimitiveTopology::TriangleList);

        static const float kIdentity[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
        const float* cameraPos = inputs.camera.pos;
        const float extra0[4] = {
            cameraPos ? cameraPos[0] : 0.0f,
            cameraPos ? cameraPos[1] : 0.0f,
            cameraPos ? cameraPos[2] : 0.0f,
            0.0f,
        };
        const float zero[4] = {};
        const RhiGpuAddress cameraCbGpu = inputs.execution.frameConstants->PushCameraCB(
            inputs.camera.pv, kIdentity, extra0, zero, zero);
        if (cameraCbGpu == 0) {
            DebugLog("FireworkSpriteRenderPass::Execute: PushCameraCB returned 0.\n");
            return false;
        }
        enc->SetGraphicsConstantBufferView(0, cameraCbGpu);

        RhiVertexBufferBinding vertexBinding{};
        vertexBinding.buffer = m_ring.Current();
        vertexBinding.offsetInBytes = 0;
        vertexBinding.strideInBytes = sizeof(Vertex);
        vertexBinding.sizeInBytes = static_cast<uint32_t>(size_t(m_capacity) * 4 * sizeof(Vertex));
        enc->SetVertexBufferBindings(0, 1, &vertexBinding);
        enc->SetIndexBufferBinding(m_indexBinding);
        enc->DrawIndexed({ m_liveStars * 6u, 1u, 0u, 0, 0u });
        return true;
    }

    bool FireworkSpriteRenderPass::Initialize(IRHIDevice& device)
    {
        if (m_initialized) {
            return true;
        }
        if (!CreatePipeline(device)) {
            DebugLog("FireworkSpriteRenderPass::Initialize: CreatePipeline failed.\n");
            return false;
        }
        m_initialized = true;
        return true;
    }

    bool FireworkSpriteRenderPass::SetCapacity(IRHIDevice& device, uint32_t starCapacity)
    {
        Release(device);
        if (starCapacity == 0 || size_t(starCapacity) * 4 * sizeof(Vertex) > UINT32_MAX) {
            return false;
        }
        std::vector<Vertex> vertices(size_t(starCapacity) * 4, Vertex{});
        if (!m_ring.Create(device, vertices.data(), vertices.size(), kVertexSlots, false)) {
            DebugLog("FireworkSpriteRenderPass::SetCapacity: vertex ring creation failed.\n");
            return false;
        }
        std::vector<uint32_t> indices;
        indices.reserve(size_t(starCapacity) * 6);
        for (uint32_t s = 0; s < starCapacity; ++s) {
            const uint32_t b = s * 4;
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
            DebugLog("FireworkSpriteRenderPass::SetCapacity: index buffer creation failed.\n");
            m_ring.Release(device);
            return false;
        }
        m_indexBinding.buffer = m_indexBuffer;
        m_indexBinding.offsetInBytes = 0;
        m_indexBinding.sizeInBytes = static_cast<uint32_t>(desc.sizeInBytes);
        m_indexBinding.is32Bit = true;
        m_capacity = starCapacity;
        m_liveStars = 0;
        return true;
    }

    bool FireworkSpriteRenderPass::Update(IRHIDevice& device, const Vertex* vertices, size_t vertexCount,
                                          uint32_t liveStars, uint64_t frame)
    {
        if (m_capacity == 0 || vertexCount != size_t(m_capacity) * 4 || liveStars > m_capacity) {
            return false;
        }
        if (!m_ring.Write(device, vertices, vertexCount, 0, size_t(liveStars) * 4, frame)) {
            return false;
        }
        m_liveStars = liveStars;
        return true;
    }

    void FireworkSpriteRenderPass::Release(IRHIDevice& device)
    {
        m_ring.Release(device);
        if (m_indexBuffer.IsValid()) {
            device.DestroyRhiResource(m_indexBuffer);
        }
        m_indexBuffer = {};
        m_indexBinding = {};
        m_capacity = 0;
        m_liveStars = 0;
    }

    bool FireworkSpriteRenderPass::CreatePipeline(IRHIDevice& device)
    {
        RhiBindingRangeDesc bindings[1]{};
        bindings[0].type = RhiBindingType::ConstantBuffer;
        bindings[0].visibility = RhiShaderStageFlags::All;
        bindings[0].baseRegister = 0; // b0 - camera CB
        bindings[0].inlineRootDescriptor = true;

        RhiPipelineLayoutDesc layoutDesc{};
        layoutDesc.bindings = bindings;
        layoutDesc.bindingCount = static_cast<uint32_t>(std::size(bindings));
        layoutDesc.allowInputAssembler = true;
        m_pipelineLayout = device.CreateRhiPipelineLayout(layoutDesc);
        if (!m_pipelineLayout.IsValid()) {
            DebugLog("FireworkSpriteRenderPass: CreateRhiPipelineLayout failed.\n");
            return false;
        }

        std::vector<uint8_t> vsBytecode;
        std::vector<uint8_t> psBytecode;
        std::string vsTarget, psTarget;
        ShaderCompilationService::ResolveEffectiveVsPsTargets(device.GetDevice(), "6_6", vsTarget, psTarget);
        if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc("FireworkSpriteRenderPass", L"Particles/FireworkSprite_VS.hlsl", "VSMain", vsTarget.c_str(), vsBytecode)) {
            DebugLog("FireworkSpriteRenderPass: VS compilation failed.\n");
            return false;
        }
        if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc("FireworkSpriteRenderPass", L"Particles/FireworkSprite_PS.hlsl", "PSMain", psTarget.c_str(), psBytecode)) {
            DebugLog("FireworkSpriteRenderPass: PS compilation failed.\n");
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

        // RhiFormat has no four-float vertex format, so color.rgb and color.w (radius) are two attributes.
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
        pipelineDesc.depthStencil.depthWriteEnabled = false;
        pipelineDesc.depthStencil.depthCompare = RhiCompareOp::GreaterEqual; // reverse-Z
        pipelineDesc.depthStencil.stencilEnabled = false;
        pipelineDesc.blend.alphaBlendEnabled = true;
        pipelineDesc.blend.additive = true;
        pipelineDesc.blend.alphaMode = RhiBlendAlphaMode::KeepDest;
        pipelineDesc.colorFormats = &colorFormat;
        pipelineDesc.colorFormatCount = 1;
        pipelineDesc.depthStencilFormat = RhiFormat::D32Float;

        m_pipeline = device.CreateRhiGraphicsPipeline(pipelineDesc);
        if (!m_pipeline.IsValid()) {
            DebugLog("FireworkSpriteRenderPass: CreateRhiGraphicsPipeline failed.\n");
            return false;
        }
        m_pipelineLayoutBindable = device.GetBindablePipelineLayoutHandle(m_pipelineLayout);
        m_pipelineBindable = device.GetBindablePipelineHandle(m_pipeline);
        if (!m_pipelineLayoutBindable.IsValid() || !m_pipelineBindable.IsValid()) {
            DebugLog("FireworkSpriteRenderPass: failed to resolve bindable pipeline handles.\n");
            return false;
        }
        return true;
    }
}
