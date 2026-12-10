#include "Renderer/Voxel/GpuSdfSphereTracer.h"

#include "Renderer/Resources/ShaderCompilationService.h"
#include "Renderer/RHI/RhiBufferHelpers.h"

#include <memory>
#include <string>
#include <vector>

namespace SasamiEngine::inline Renderer::Voxel
{
    namespace
    {
        using namespace RHI::RhiBufferHelpers;

        constexpr uint32_t kGroupSize = 8;
        constexpr uint32_t kBindingCount = 3;

        // Mirrors TraceParams in SdfSphereTrace_CS.hlsl (structured element, 112 bytes).
        struct TraceParamsGpu
        {
            float position[3];
            float tanHalfFovY;
            float right[3];
            float tanHalfFovX;
            float up[3];
            float voxelSize;
            float forward[3];
            float invVoxelSize;
            float gridOrigin[3];
            float hitEpsilon;
            uint32_t dim[3];
            uint32_t maxSteps;
            uint32_t width;
            uint32_t height;
            float stepScale;
            float minStep;
        };
        static_assert(sizeof(TraceParamsGpu) == 112, "TraceParamsGpu must match the HLSL TraceParams layout");
    }

    bool GpuSdfSphereTracer::Initialize(IRhiDevice& device, std::string& outError)
    {
        if (m_device != nullptr)
        {
            return true;
        }
        if (device.GetRhiBackendApi() != RhiBackendApi::DirectX12)
        {
            outError = "GpuSdfSphereTracer: only the D3D12 backend is supported";
            return false;
        }

        std::vector<uint8_t> bytecode;
        if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc(
                "Voxel", L"Compute/Voxel/SdfSphereTrace_CS.hlsl", "CSMain", "cs_6_0", bytecode)
            || bytecode.empty())
        {
            outError = "GpuSdfSphereTracer: failed to compile SdfSphereTrace_CS.hlsl";
            return false;
        }

        RhiShaderModuleDesc shaderDesc{};
        shaderDesc.bytecode = bytecode.data();
        shaderDesc.bytecodeSize = bytecode.size();
        shaderDesc.entryPoint = "CSMain";
        shaderDesc.stage = RhiShaderStageFlags::Compute;
        if (!device.CreateRhiShaderModule(shaderDesc).IsValid())
        {
            outError = "GpuSdfSphereTracer: failed to create the compute shader module";
            return false;
        }

        // t0 is a texture, t1 and u0 are structured buffers (same layout as GpuSdfTextureReadback).
        RhiBindingRangeDesc bindings[kBindingCount]{};
        for (uint32_t i = 0; i < kBindingCount; ++i)
        {
            bindings[i].type = (i < 2) ? RhiBindingType::ShaderResource : RhiBindingType::UnorderedAccess;
            bindings[i].visibility = RhiShaderStageFlags::Compute;
            bindings[i].baseRegister = (i < 2) ? i : 0;
            bindings[i].registerSpace = 0;
            bindings[i].descriptorCount = 1;
            bindings[i].inlineRootDescriptor = false;
            bindings[i].bufferResource = i != 0;
        }

        RhiPipelineLayoutDesc layoutDesc{};
        layoutDesc.bindings = bindings;
        layoutDesc.bindingCount = kBindingCount;
        layoutDesc.allowInputAssembler = false;
        const RhiPipelineLayoutHandle layout = device.CreateRhiPipelineLayout(layoutDesc);
        if (!layout.IsValid())
        {
            outError = "GpuSdfSphereTracer: failed to create the pipeline layout";
            return false;
        }

        RhiComputePipelineDesc pipelineDesc{};
        pipelineDesc.layout = layout;
        pipelineDesc.shader = shaderDesc;
        const RhiPipelineHandle pipeline = device.CreateRhiComputePipeline(pipelineDesc);
        if (!pipeline.IsValid())
        {
            outError = "GpuSdfSphereTracer: failed to create the compute pipeline";
            return false;
        }

        const RhiPipelineLayoutHandle bindableLayout = device.GetBindablePipelineLayoutHandle(layout);
        const RhiPipelineHandle bindablePipeline = device.GetBindablePipelineHandle(pipeline);
        if (!bindableLayout.IsValid() || !bindablePipeline.IsValid())
        {
            outError = "GpuSdfSphereTracer: failed to resolve bindable pipeline handles";
            return false;
        }

        const RhiDescriptorAllocation descriptors =
            device.AllocateRhiDescriptors(RhiDescriptorHeapType::CbvSrvUav, kBindingCount, true);
        if (!descriptors.IsValid() || descriptors.heap.id == 0)
        {
            outError = "GpuSdfSphereTracer: failed to allocate shader-visible descriptors";
            return false;
        }

        m_bindableLayout = bindableLayout;
        m_bindablePipeline = bindablePipeline;
        m_descriptors = descriptors;
        m_device = &device;
        return true;
    }

    bool GpuSdfSphereTracer::Trace(RhiTextureHandle texture, const VoxelGridDesc& desc, const SdfTraceCamera& camera,
                                   uint32_t width, uint32_t height, const SdfTraceSettings& settings,
                                   std::vector<GpuSdfTracePixel>& outPixels, std::string& outError)
    {
        if (m_device == nullptr)
        {
            outError = "GpuSdfSphereTracer: not initialized";
            return false;
        }
        if (!texture.IsValid() || width == 0 || height == 0 || desc.dimX == 0 || desc.dimY == 0 || desc.dimZ == 0
            || desc.voxelSize <= 0.0f)
        {
            outError = "GpuSdfSphereTracer: invalid texture, grid or image size";
            return false;
        }

        TraceParamsGpu params{};
        for (int i = 0; i < 3; ++i)
        {
            params.position[i] = camera.position[i];
            params.right[i] = camera.right[i];
            params.up[i] = camera.up[i];
            params.forward[i] = camera.forward[i];
            params.gridOrigin[i] = desc.origin[i];
        }
        params.tanHalfFovY = camera.tanHalfFovY;
        params.tanHalfFovX = camera.tanHalfFovX;
        params.voxelSize = desc.voxelSize;
        // Computed here like TraceSdfRay does, so the GPU does not repeat this division.
        params.invVoxelSize = 1.0f / desc.voxelSize;
        params.hitEpsilon = settings.hitEpsilon;
        params.dim[0] = desc.dimX;
        params.dim[1] = desc.dimY;
        params.dim[2] = desc.dimZ;
        params.maxSteps = settings.maxSteps;
        params.width = width;
        params.height = height;
        params.stepScale = settings.stepScale;
        params.minStep = settings.minStep;

        const uint64_t pixelCount = static_cast<uint64_t>(width) * height;
        const uint64_t outputBytes = pixelCount * sizeof(GpuSdfTracePixel);

        BufferGuard guard(*m_device);
        const RhiBufferHandle paramsBuffer = guard.Create(
            MakeBufferDesc(sizeof(TraceParamsGpu), sizeof(TraceParamsGpu),
                           RhiBufferUsageFlags::ShaderResource | RhiBufferUsageFlags::Structured,
                           RhiMemoryUsage::GpuOnly, RhiResourceState::ShaderResource),
            &params);
        const RhiBufferHandle outputBuffer = guard.Create(
            MakeBufferDesc(outputBytes, sizeof(GpuSdfTracePixel),
                           RhiBufferUsageFlags::UnorderedAccess | RhiBufferUsageFlags::CopySource
                               | RhiBufferUsageFlags::Structured,
                           RhiMemoryUsage::GpuOnly, RhiResourceState::UnorderedAccess),
            nullptr);
        const RhiBufferHandle readbackBuffer = guard.Create(
            MakeBufferDesc(outputBytes, 0, RhiBufferUsageFlags::CopyDest,
                           RhiMemoryUsage::GpuToCpu, RhiResourceState::CopyDest),
            nullptr);
        if (!paramsBuffer.IsValid() || !outputBuffer.IsValid() || !readbackBuffer.IsValid())
        {
            outError = "GpuSdfSphereTracer: failed to create GPU buffers";
            return false;
        }

        RhiTextureViewDesc textureView{};
        textureView.format = RhiFormat::R32Float;
        textureView.dimension = RhiTextureViewDimension::Texture3D;
        textureView.baseMipLevel = 0;
        textureView.mipLevelCount = 1;

        const uint64_t cpuBase = m_descriptors.cpu.ptr;
        const uint64_t increment = m_descriptors.increment;
        const bool viewsOk =
            m_device->CreateRhiShaderResourceView(texture, textureView, { cpuBase })
            && m_device->CreateRhiBufferShaderResourceView(
                paramsBuffer, MakeStructuredView(sizeof(TraceParamsGpu), sizeof(TraceParamsGpu)),
                { cpuBase + increment })
            && m_device->CreateRhiBufferUnorderedAccessView(
                outputBuffer, MakeStructuredView(outputBytes, sizeof(GpuSdfTracePixel)), { cpuBase + 2 * increment });
        if (!viewsOk)
        {
            outError = "GpuSdfSphereTracer: failed to create views";
            return false;
        }

        std::unique_ptr<IRhiCommandEncoder> encoder = m_device->CreateCommandEncoder(RhiQueueType::Graphics);
        if (!encoder)
        {
            outError = "GpuSdfSphereTracer: failed to create a command encoder";
            return false;
        }

        encoder->BeginDebugLabel("Voxel.SdfSphereTrace");
        encoder->SetDescriptorHeap(m_descriptors.heap);
        encoder->SetComputePipelineLayout(m_bindableLayout);
        encoder->SetComputePipeline(m_bindablePipeline);
        for (uint32_t i = 0; i < kBindingCount; ++i)
        {
            encoder->SetComputeDescriptorTable(i, RhiGpuDescriptorHandle{ m_descriptors.gpu.ptr + i * increment });
        }

        RhiDispatchDesc dispatch{};
        dispatch.groupCountX = (width + kGroupSize - 1) / kGroupSize;
        dispatch.groupCountY = (height + kGroupSize - 1) / kGroupSize;
        dispatch.groupCountZ = 1;
        encoder->Dispatch(dispatch);

        encoder->UavBarrier(&outputBuffer, 1);

        RhiResourceTransitionDesc toCopy{};
        toCopy.resource = outputBuffer;
        toCopy.before = RhiResourceState::UnorderedAccess;
        toCopy.after = RhiResourceState::CopySource;
        encoder->TransitionResources(&toCopy, 1);

        RhiBufferCopyDesc copy{};
        copy.source = outputBuffer;
        copy.destination = readbackBuffer;
        copy.sizeInBytes = outputBytes;
        encoder->CopyBuffer(copy);
        encoder->EndDebugLabel();

        if (!m_device->SubmitCommandEncoder(*encoder, RhiQueueType::Graphics))
        {
            outError = "GpuSdfSphereTracer: failed to submit the command encoder";
            return false;
        }
        if (!m_device->WaitForRhiIdle())
        {
            outError = "GpuSdfSphereTracer: waiting for the GPU failed";
            return false;
        }

        outPixels.resize(static_cast<size_t>(pixelCount));
        if (!m_device->ReadRhiBuffer(readbackBuffer, 0, outPixels.data(), outputBytes))
        {
            outError = "GpuSdfSphereTracer: failed to read back the pixels";
            return false;
        }
        return true;
    }
}
