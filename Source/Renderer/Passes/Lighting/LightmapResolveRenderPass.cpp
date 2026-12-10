#include "Renderer/Passes/Lighting/LightmapResolveRenderPass.h"

import Sasami.Common;
#include "Renderer/Lightmap/LightmapScene.h"
#include "Renderer/RenderGraph/RenderGraph.h"
#include "Renderer/Resources/RenderPipelineStateCache.h"
#include "Renderer/Resources/ShaderCompilationService.h"
#include "Renderer/RHI/RhiBufferHelpers.h"

#include <cstdio>
#include <vector>

namespace SasamiEngine::inline Renderer
{
    namespace
    {
        using namespace RHI::RhiBufferHelpers;

        struct ResolveVertex
        {
            float position[3]; // world space
            float uv2[2];      // page [0,1]
        };
        static_assert(sizeof(ResolveVertex) == 20, "must match LightmapResolve_VS.hlsl VSIn");
    }

    void LightmapResolveRenderPass::BuildRequirements(RenderPassRequirementBuilder& builder) const
    {
        builder.RequireRhiGraphicsBase();
        builder.RequireSrvHeap();
        builder.RequireCameraPV();
        builder.RequireFrameConstants();
    }

    void LightmapResolveRenderPass::Setup(RenderGraphBuilder& builder) const
    {
        if (!m_active) {
            builder.DependsOnPrevious();
            return;
        }
        builder.Read("GBufferNormal");
        builder.Write("LightmapScreen");
        builder.UseColorTarget("LightmapScreen");
        builder.DependsOnPrevious();
    }

    bool LightmapResolveRenderPass::Execute(const RenderPassContextView& context) const
    {
        if (!m_active || m_indexCount == 0) {
            return true;
        }
        if (!context.IsSatisfied()) {
            DebugLog("LightmapResolveRenderPass::Execute: runtime context is invalid.\n");
            return false;
        }
        const RenderPassFrameInputs& inputs = context.Inputs();
        if (inputs.camera.pos == nullptr || inputs.gbuffer.normalSrv.ptr == 0) {
            return true;
        }
        IRhiCommandEncoder* enc = inputs.execution.commandEncoder;
        enc->SetGraphicsPipelineLayout(m_pipelineLayoutBindable);
        enc->SetGraphicsPipeline(m_pipelineBindable);
        enc->SetViewports(reinterpret_cast<const RhiViewport*>(inputs.execution.viewport), 1);
        enc->SetScissors(reinterpret_cast<const RhiRect*>(inputs.execution.scissorRect), 1);
        enc->SetPrimitiveTopology(RhiPrimitiveTopology::TriangleList);
        enc->SetDescriptorHeap(RenderPipelineStateCache::MakeDescriptorHeapHandle(*inputs.execution.srvHeap));

        static const float kIdentity[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
        const float cameraPos[4] = { inputs.camera.pos[0], inputs.camera.pos[1], inputs.camera.pos[2], 0.0f };
        const float pageSize[4] = { static_cast<float>(m_pageWidth), static_cast<float>(m_pageHeight), 0.0f, 0.0f };
        const float zero[4] = {};
        const RhiGpuAddress cb = inputs.execution.frameConstants->PushCameraCB(
            inputs.camera.pv, kIdentity, cameraPos, pageSize, zero);
        if (cb == 0) {
            DebugLog("LightmapResolveRenderPass::Execute: camera CB push failed.\n");
            return false;
        }
        // [0] b0 camera CB, [1] t0 texels, [2] t1 GBufferNormal.
        enc->SetGraphicsConstantBufferView(0, cb);
        enc->SetGraphicsShaderResourceView(1, m_texelBufferGpu);
        enc->SetGraphicsDescriptorTable(2, { inputs.gbuffer.normalSrv.ptr });
        enc->SetVertexBufferBindings(0, 1, &m_vertexBinding);
        enc->SetIndexBufferBinding(m_indexBinding);
        enc->DrawIndexed({ m_indexCount, 1u, 0u, 0, 0u });
        return true;
    }

    bool LightmapResolveRenderPass::CreatePipeline(IRHIDevice& device, std::string& outError)
    {
        RhiBindingRangeDesc bindings[3]{};
        bindings[0].type = RhiBindingType::ConstantBuffer;
        bindings[0].visibility = RhiShaderStageFlags::All;
        bindings[0].baseRegister = 0; // b0
        bindings[0].inlineRootDescriptor = true;
        bindings[1].type = RhiBindingType::ShaderResource;
        bindings[1].visibility = RhiShaderStageFlags::Pixel;
        bindings[1].baseRegister = 0; // t0 texels
        bindings[1].inlineRootDescriptor = true;
        bindings[2].type = RhiBindingType::ShaderResource;
        bindings[2].visibility = RhiShaderStageFlags::Pixel;
        bindings[2].baseRegister = 1; // t1 GBufferNormal (table)
        bindings[2].descriptorCount = 1;

        RhiPipelineLayoutDesc layoutDesc{};
        layoutDesc.bindings = bindings;
        layoutDesc.bindingCount = static_cast<uint32_t>(std::size(bindings));
        layoutDesc.allowInputAssembler = true;
        m_pipelineLayout = device.CreateRhiPipelineLayout(layoutDesc);
        if (!m_pipelineLayout.IsValid()) {
            outError = "LightmapResolveRenderPass: CreateRhiPipelineLayout failed";
            return false;
        }

        std::vector<uint8_t> vsBytecode;
        std::vector<uint8_t> psBytecode;
        std::string vsTarget, psTarget;
        ShaderCompilationService::ResolveEffectiveVsPsTargets(device.GetDevice(), "6_6", vsTarget, psTarget);
        if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc("LightmapResolve", L"Raster/Lighting/Lightmap/LightmapResolve_VS.hlsl",
                                                                     "VSMain", vsTarget.c_str(), vsBytecode) ||
            !ShaderCompilationService::GetOrCompileShaderBytecodeDxc("LightmapResolve", L"Raster/Lighting/Lightmap/LightmapResolve_PS.hlsl",
                                                                     "PSMain", psTarget.c_str(), psBytecode)) {
            outError = "LightmapResolveRenderPass: shader compilation failed";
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
        vertexBinding.stride = sizeof(ResolveVertex);
        vertexBinding.inputRate = RhiInputRate::PerVertex;
        RhiVertexAttributeDesc vertexAttributes[2]{};
        vertexAttributes[0].semantic = "POSITION";
        vertexAttributes[0].format = RhiFormat::R32G32B32Float;
        vertexAttributes[0].binding = 0;
        vertexAttributes[0].offset = 0;
        vertexAttributes[1].semantic = "TEXCOORD";
        vertexAttributes[1].format = RhiFormat::R32G32Float;
        vertexAttributes[1].binding = 0;
        vertexAttributes[1].offset = 12;

        const RhiFormat colorFormat = RhiFormat::R8G8B8A8UNorm;
        RhiGraphicsPipelineDesc pipelineDesc{};
        pipelineDesc.layout = m_pipelineLayout;
        pipelineDesc.shaders = shaders;
        pipelineDesc.shaderCount = static_cast<uint32_t>(std::size(shaders));
        pipelineDesc.vertexBindings = &vertexBinding;
        pipelineDesc.vertexBindingCount = 1;
        pipelineDesc.vertexAttributes = vertexAttributes;
        pipelineDesc.vertexAttributeCount = static_cast<uint32_t>(std::size(vertexAttributes));
        pipelineDesc.topology = RhiPrimitiveTopology::TriangleList;
        // No culling: the PS discards back faces itself and the distance test picks the visible surface.
        pipelineDesc.raster.cullMode = RhiCullMode::None;
        pipelineDesc.depthStencil.depthTestEnabled = false;
        pipelineDesc.depthStencil.depthWriteEnabled = false;
        pipelineDesc.depthStencil.stencilEnabled = false;
        pipelineDesc.colorFormats = &colorFormat;
        pipelineDesc.colorFormatCount = 1;
        pipelineDesc.depthStencilFormat = RhiFormat::Unknown;
        m_pipeline = device.CreateRhiGraphicsPipeline(pipelineDesc);
        if (!m_pipeline.IsValid()) {
            outError = "LightmapResolveRenderPass: CreateRhiGraphicsPipeline failed";
            return false;
        }
        m_pipelineLayoutBindable = device.GetBindablePipelineLayoutHandle(m_pipelineLayout);
        m_pipelineBindable = device.GetBindablePipelineHandle(m_pipeline);
        if (!m_pipelineLayoutBindable.IsValid() || !m_pipelineBindable.IsValid()) {
            outError = "LightmapResolveRenderPass: failed to resolve bindable pipeline handles";
            return false;
        }
        return true;
    }

    void LightmapResolveRenderPass::ReleaseBuffers(IRHIDevice& device)
    {
        for (RhiBufferHandle* buffer : { &m_vertexBuffer, &m_indexBuffer, &m_texelBuffer }) {
            if (buffer->IsValid()) {
                device.DestroyRhiResource(*buffer);
            }
            *buffer = {};
        }
        m_vertexBinding = {};
        m_indexBinding = {};
        m_texelBufferGpu = 0;
        m_indexCount = 0;
        m_pageWidth = 0;
        m_pageHeight = 0;
    }

    bool LightmapResolveRenderPass::Upload(IRHIDevice& device, const Lightmap::LightmapScene& scene, std::string& outError)
    {
        if (!scene.ok || !scene.sun.valid) {
            outError = "no lightmap scene with a sun bake";
            return false;
        }
        const Lightmap::LightmapAtlasLayout& layout = scene.layout;
        if (scene.sun.texels.size() != static_cast<size_t>(layout.width) * layout.height ||
            layout.meshes.size() != scene.inputs.size()) {
            outError = "lightmap scene does not match its sun bake";
            return false;
        }
        if (!m_pipelineBindable.IsValid() && !CreatePipeline(device, outError)) {
            return false;
        }

        std::vector<ResolveVertex> vertices;
        std::vector<uint32_t> indices;
        for (size_t m = 0; m < scene.inputs.size(); ++m) {
            const Lightmap::LightmapUnwrapInput& input = scene.inputs[m];
            const Lightmap::LightmapMeshLayout& meshLayout = layout.meshes[m];
            const float* M = input.objectToWorld;
            const uint32_t base = static_cast<uint32_t>(vertices.size());
            for (size_t v = 0; v < meshLayout.sourceVertex.size(); ++v) {
                const float* p = input.mesh->vertices[meshLayout.sourceVertex[v]].position;
                ResolveVertex out{};
                for (int k = 0; k < 3; ++k) {
                    out.position[k] = p[0] * M[k] + p[1] * M[4 + k] + p[2] * M[8 + k] + M[12 + k];
                }
                out.uv2[0] = meshLayout.uv2[v * 2 + 0];
                out.uv2[1] = meshLayout.uv2[v * 2 + 1];
                vertices.push_back(out);
            }
            for (uint32_t index : meshLayout.indices) {
                indices.push_back(base + index);
            }
        }
        if (indices.empty()) {
            outError = "lightmap scene has no triangles";
            return false;
        }

        const uint64_t vertexBytes = vertices.size() * sizeof(ResolveVertex);
        const uint64_t indexBytes = indices.size() * sizeof(uint32_t);
        const uint64_t texelBytes = scene.sun.texels.size() * sizeof(uint32_t);
        // Built aside first so a failed creation keeps the previous upload on screen.
        RhiBufferHandle created[3] = {
            device.CreateRhiBuffer(
                MakeBufferDesc(vertexBytes, sizeof(ResolveVertex), RhiBufferUsageFlags::Vertex,
                               RhiMemoryUsage::GpuOnly, RhiResourceState::Common),
                vertices.data()),
            device.CreateRhiBuffer(
                MakeBufferDesc(indexBytes, sizeof(uint32_t), RhiBufferUsageFlags::Index,
                               RhiMemoryUsage::GpuOnly, RhiResourceState::Common),
                indices.data()),
            device.CreateRhiBuffer(
                MakeBufferDesc(texelBytes, sizeof(uint32_t), RhiBufferUsageFlags::ShaderResource | RhiBufferUsageFlags::Structured,
                               RhiMemoryUsage::GpuOnly, RhiResourceState::ShaderResource),
                scene.sun.texels.data()),
        };
        if (!created[0].IsValid() || !created[1].IsValid() || !created[2].IsValid()) {
            for (RhiBufferHandle& buffer : created) {
                if (buffer.IsValid()) {
                    device.DestroyRhiResource(buffer);
                }
            }
            outError = "LightmapResolveRenderPass: buffer creation failed";
            return false;
        }

        // The previous buffers may still be read by a frame in flight.
        device.WaitForGPU();
        ReleaseBuffers(device);
        m_vertexBuffer = created[0];
        m_indexBuffer = created[1];
        m_texelBuffer = created[2];
        m_vertexBinding.buffer = m_vertexBuffer;
        m_vertexBinding.offsetInBytes = 0;
        m_vertexBinding.strideInBytes = sizeof(ResolveVertex);
        m_vertexBinding.sizeInBytes = static_cast<uint32_t>(vertexBytes);
        m_indexBinding.buffer = m_indexBuffer;
        m_indexBinding.offsetInBytes = 0;
        m_indexBinding.sizeInBytes = static_cast<uint32_t>(indexBytes);
        m_indexBinding.is32Bit = true;
        m_texelBufferGpu = device.GetRhiBufferGpuAddress(m_texelBuffer);
        m_indexCount = static_cast<uint32_t>(indices.size());
        m_pageWidth = layout.width;
        m_pageHeight = layout.height;
        char message[160];
        std::snprintf(message, sizeof(message), "LightmapResolveRenderPass::Upload: %zu vertices, %u indices, page %ux%u.\n",
                      vertices.size(), m_indexCount, m_pageWidth, m_pageHeight);
        DebugLog(message);
        return true;
    }
}
