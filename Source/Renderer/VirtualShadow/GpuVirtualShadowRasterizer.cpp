#include "Renderer/VirtualShadow/GpuVirtualShadowRasterizer.h"

#include "Renderer/VirtualShadow/VirtualShadowClipmap.h"
#include "Renderer/Resources/ShaderCompilationService.h"
#include "Renderer/RHI/RhiBufferHelpers.h"

#include <cstring>
#include <memory>

namespace SasamiEngine::inline Renderer::VirtualShadow
{
    namespace
    {
        using namespace RHI::RhiBufferHelpers;

        // Root parameter order of the pipeline layout (t0, t1, t2, t3, u0).
        enum RootSlot : uint32_t
        {
            ROOT_PARAMS = 0,
            ROOT_LEVELS,
            ROOT_VERTICES,
            ROOT_PAGE_TABLE,
            ROOT_POOL,
            ROOT_COUNT,
        };

        // Mirrors VsmRasterParams in VirtualShadowRaster.hlsl (structured element).
        struct VsmRasterParamsGpu
        {
            float right[4];
            float up[4];
            float forwardHalfInvDepthRange[4];
            uint32_t poolPagesPerAxis;
            uint32_t pad[3];
        };
        static_assert(sizeof(VsmRasterParamsGpu) == 64, "VsmRasterParamsGpu must match the HLSL VsmRasterParams layout");

        bool CompileStage(const char* entry, const char* profile, RhiShaderStageFlags stage,
                          std::vector<uint8_t>& outBytecode, RhiShaderModuleDesc& outDesc)
        {
            if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc(
                    "VirtualShadowRaster", L"Raster/Shadow/VirtualShadowRaster.hlsl", entry, profile, outBytecode)
                || outBytecode.empty())
            {
                return false;
            }
            outDesc.bytecode = outBytecode.data();
            outDesc.bytecodeSize = outBytecode.size();
            outDesc.entryPoint = entry;
            outDesc.stage = stage;
            return true;
        }
    }

    bool GpuVirtualShadowRasterizer::Initialize(IRhiDevice& device, std::string& outError)
    {
        if (m_device != nullptr)
        {
            return true;
        }
        if (device.GetRhiBackendApi() != RhiBackendApi::DirectX12)
        {
            outError = "GpuVirtualShadowRasterizer: only the D3D12 backend is supported";
            return false;
        }

        RhiBindingRangeDesc bindings[ROOT_COUNT]{};
        for (uint32_t i = 0; i < ROOT_COUNT; ++i)
        {
            const bool srv = i < ROOT_POOL;
            bindings[i].type = srv ? RhiBindingType::ShaderResource : RhiBindingType::UnorderedAccess;
            bindings[i].visibility = RhiShaderStageFlags::Vertex | RhiShaderStageFlags::Pixel;
            bindings[i].baseRegister = srv ? i : 0;
            bindings[i].registerSpace = 0;
            bindings[i].descriptorCount = 1;
            bindings[i].inlineRootDescriptor = true;
            bindings[i].bufferResource = true;
        }
        RhiPipelineLayoutDesc layoutDesc{};
        layoutDesc.bindings = bindings;
        layoutDesc.bindingCount = ROOT_COUNT;
        layoutDesc.allowInputAssembler = false;
        const RhiPipelineLayoutHandle layout = device.CreateRhiPipelineLayout(layoutDesc);
        if (!layout.IsValid())
        {
            outError = "GpuVirtualShadowRasterizer: failed to create the pipeline layout";
            return false;
        }

        std::vector<uint8_t> vsBytecode;
        std::vector<uint8_t> psBytecode;
        RhiShaderModuleDesc shaders[2]{};
        if (!CompileStage("VSMain", "vs_6_0", RhiShaderStageFlags::Vertex, vsBytecode, shaders[0]) ||
            !CompileStage("PSMain", "ps_6_0", RhiShaderStageFlags::Pixel, psBytecode, shaders[1]))
        {
            outError = "GpuVirtualShadowRasterizer: failed to compile VirtualShadowRaster.hlsl";
            return false;
        }

        // No render target and no depth buffer: the pixel shader's atomic into the pool is the only
        // output. Both windings are casters; depth clip off pancakes casters outside the slab.
        RhiGraphicsPipelineDesc pipelineDesc{};
        pipelineDesc.layout = layout;
        pipelineDesc.shaders = shaders;
        pipelineDesc.shaderCount = 2;
        pipelineDesc.topology = RhiPrimitiveTopology::TriangleList;
        pipelineDesc.raster.cullMode = RhiCullMode::None;
        pipelineDesc.raster.depthClipEnabled = false;
        pipelineDesc.depthStencil.depthTestEnabled = false;
        pipelineDesc.depthStencil.depthWriteEnabled = false;
        pipelineDesc.blend.colorWriteEnabled = false;
        const RhiPipelineHandle pipeline = device.CreateRhiGraphicsPipeline(pipelineDesc);
        if (!pipeline.IsValid())
        {
            outError = "GpuVirtualShadowRasterizer: failed to create the graphics pipeline";
            return false;
        }
        m_layout = device.GetBindablePipelineLayoutHandle(layout);
        m_pipeline = device.GetBindablePipelineHandle(pipeline);
        if (!m_layout.IsValid() || !m_pipeline.IsValid())
        {
            outError = "GpuVirtualShadowRasterizer: failed to resolve the bindable pipeline handles";
            Shutdown();
            return false;
        }
        m_device = &device;
        return true;
    }

    void GpuVirtualShadowRasterizer::Shutdown()
    {
        m_layout = {};
        m_pipeline = {};
        m_device = nullptr;
    }

    bool GpuVirtualShadowRasterizer::RasterizeAndReadback(const VirtualShadowClipmap& clipmap,
                                                          const std::vector<float>& triangles,
                                                          const std::vector<uint32_t>& pageTable,
                                                          std::vector<uint32_t>& outPool, std::string& outError)
    {
        if (m_device == nullptr)
        {
            outError = "GpuVirtualShadowRasterizer: not initialized";
            return false;
        }
        const std::vector<ClipmapLevel>& levels = clipmap.Levels();
        const uint32_t vertexCount = static_cast<uint32_t>(triangles.size() / 3);
        if (levels.empty() || vertexCount == 0 || vertexCount % 3 != 0 || triangles.size() % 3 != 0)
        {
            outError = "GpuVirtualShadowRasterizer: need clipmap levels and whole triangles";
            return false;
        }
        if (pageTable.size() != levels.size() * PAGES_PER_LEVEL)
        {
            outError = "GpuVirtualShadowRasterizer: page table size does not match the clipmap";
            return false;
        }
        const uint32_t poolPagesPerAxis = clipmap.Settings().poolPagesPerAxis;
        if (poolPagesPerAxis < 1 || poolPagesPerAxis > 64)
        {
            outError = "GpuVirtualShadowRasterizer: poolPagesPerAxis must be in 1..64";
            return false;
        }

        VsmRasterParamsGpu params{};
        for (int k = 0; k < 3; ++k)
        {
            params.right[k] = clipmap.LightRight()[k];
            params.up[k] = clipmap.LightUp()[k];
            params.forwardHalfInvDepthRange[k] = clipmap.LightForward()[k];
        }
        params.forwardHalfInvDepthRange[3] = clipmap.HalfInvDepthRange();
        params.poolPagesPerAxis = poolPagesPerAxis;

        std::vector<float> levelData(levels.size() * 4);
        for (size_t i = 0; i < levels.size(); ++i)
        {
            levelData[i * 4 + 0] = levels[i].center[0];
            levelData[i * 4 + 1] = levels[i].center[1];
            levelData[i * 4 + 2] = levels[i].center[2];
            levelData[i * 4 + 3] = levels[i].halfInvRadius;
        }
        std::vector<float> vertexData(static_cast<size_t>(vertexCount) * 4, 0.0f);
        for (uint32_t v = 0; v < vertexCount; ++v)
        {
            std::memcpy(&vertexData[static_cast<size_t>(v) * 4], &triangles[static_cast<size_t>(v) * 3], 3 * sizeof(float));
        }

        const uint32_t poolSize = poolPagesPerAxis * PAGE_SIZE;
        const uint64_t poolBytes = static_cast<uint64_t>(poolSize) * poolSize * sizeof(uint32_t);
        const std::vector<uint32_t> zeros(static_cast<size_t>(poolSize) * poolSize, 0u);

        BufferGuard guard(*m_device);
        const RhiBufferUsageFlags srvUsage = RhiBufferUsageFlags::ShaderResource | RhiBufferUsageFlags::Structured;
        const RhiBufferHandle paramsBuffer = guard.Create(
            MakeBufferDesc(sizeof(params), sizeof(params), srvUsage, RhiMemoryUsage::GpuOnly, RhiResourceState::ShaderResource),
            &params);
        const RhiBufferHandle levelBuffer = guard.Create(
            MakeBufferDesc(levelData.size() * sizeof(float), 4 * sizeof(float), srvUsage, RhiMemoryUsage::GpuOnly,
                           RhiResourceState::ShaderResource),
            levelData.data());
        const RhiBufferHandle vertexBuffer = guard.Create(
            MakeBufferDesc(vertexData.size() * sizeof(float), 4 * sizeof(float), srvUsage, RhiMemoryUsage::GpuOnly,
                           RhiResourceState::ShaderResource),
            vertexData.data());
        const RhiBufferHandle tableBuffer = guard.Create(
            MakeBufferDesc(pageTable.size() * sizeof(uint32_t), sizeof(uint32_t), srvUsage, RhiMemoryUsage::GpuOnly,
                           RhiResourceState::ShaderResource),
            pageTable.data());
        const RhiBufferHandle poolBuffer = guard.Create(
            MakeBufferDesc(poolBytes, sizeof(uint32_t),
                           RhiBufferUsageFlags::UnorderedAccess | RhiBufferUsageFlags::CopySource | RhiBufferUsageFlags::Structured,
                           RhiMemoryUsage::GpuOnly, RhiResourceState::UnorderedAccess),
            zeros.data());
        const RhiBufferHandle poolReadback = guard.Create(
            MakeBufferDesc(poolBytes, 0, RhiBufferUsageFlags::CopyDest, RhiMemoryUsage::GpuToCpu, RhiResourceState::CopyDest),
            nullptr);
        if (!paramsBuffer.IsValid() || !levelBuffer.IsValid() || !vertexBuffer.IsValid() || !tableBuffer.IsValid() ||
            !poolBuffer.IsValid() || !poolReadback.IsValid())
        {
            outError = "GpuVirtualShadowRasterizer: failed to create buffers";
            return false;
        }
        const RhiGpuAddress addresses[ROOT_COUNT] = {
            m_device->GetRhiBufferGpuAddress(paramsBuffer), m_device->GetRhiBufferGpuAddress(levelBuffer),
            m_device->GetRhiBufferGpuAddress(vertexBuffer), m_device->GetRhiBufferGpuAddress(tableBuffer),
            m_device->GetRhiBufferGpuAddress(poolBuffer),
        };
        for (RhiGpuAddress address : addresses)
        {
            if (address == 0)
            {
                outError = "GpuVirtualShadowRasterizer: failed to resolve GPU addresses";
                return false;
            }
        }

        std::unique_ptr<IRhiCommandEncoder> encoder = m_device->CreateCommandEncoder(RhiQueueType::Graphics);
        if (!encoder)
        {
            outError = "GpuVirtualShadowRasterizer: failed to create a command encoder";
            return false;
        }

        encoder->BeginDebugLabel("VirtualShadow.Raster");
        encoder->SetRenderTargets(0, nullptr, nullptr);
        encoder->SetGraphicsPipelineLayout(m_layout);
        encoder->SetGraphicsPipeline(m_pipeline);
        for (uint32_t slot = ROOT_PARAMS; slot < ROOT_POOL; ++slot)
        {
            encoder->SetGraphicsShaderResourceView(slot, addresses[slot]);
        }
        encoder->SetGraphicsUnorderedAccessView(ROOT_POOL, addresses[ROOT_POOL]);
        RhiViewport viewport{};
        viewport.width = static_cast<float>(VIRTUAL_SIZE);
        viewport.height = static_cast<float>(VIRTUAL_SIZE);
        const RhiRect scissor{ 0, 0, static_cast<int32_t>(VIRTUAL_SIZE), static_cast<int32_t>(VIRTUAL_SIZE) };
        encoder->SetViewports(&viewport, 1);
        encoder->SetScissors(&scissor, 1);
        encoder->SetPrimitiveTopology(RhiPrimitiveTopology::TriangleList);
        RhiDrawDesc draw{};
        draw.vertexCount = vertexCount;
        draw.instanceCount = static_cast<uint32_t>(levels.size());   // SV_InstanceID = level index
        encoder->Draw(draw);

        RhiResourceTransitionDesc toCopy{};
        toCopy.resource = poolBuffer;
        toCopy.before = RhiResourceState::UnorderedAccess;
        toCopy.after = RhiResourceState::CopySource;
        encoder->TransitionResources(&toCopy, 1);
        RhiBufferCopyDesc copy{};
        copy.source = poolBuffer;
        copy.destination = poolReadback;
        copy.sizeInBytes = poolBytes;
        encoder->CopyBuffer(copy);
        encoder->EndDebugLabel();

        if (!m_device->SubmitCommandEncoder(*encoder, RhiQueueType::Graphics))
        {
            outError = "GpuVirtualShadowRasterizer: failed to submit the command encoder";
            return false;
        }
        if (!m_device->WaitForRhiIdle())
        {
            outError = "GpuVirtualShadowRasterizer: waiting for the GPU failed";
            return false;
        }
        outPool.resize(static_cast<size_t>(poolSize) * poolSize);
        if (!m_device->ReadRhiBuffer(poolReadback, 0, outPool.data(), poolBytes))
        {
            outError = "GpuVirtualShadowRasterizer: failed to read back";
            return false;
        }
        return true;
    }
}
