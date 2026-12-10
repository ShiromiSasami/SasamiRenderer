#include "Renderer/Fluid/GpuIsoSurfaceExtractor.h"

#include "Renderer/Resources/ShaderCompilationService.h"
#include "Renderer/RHI/RhiBufferHelpers.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace SasamiEngine::inline Renderer::Fluid
{
    namespace
    {
        using namespace RHI::RhiBufferHelpers;

        constexpr uint32_t kBindingCount = 4;
        constexpr uint32_t kExtractThreadsPerAxis = 4;
        constexpr uint32_t kVertexStrideBytes = sizeof(Vertex);

        // Mirrors IsoParams in IsoSurfaceMT_CS.hlsl (structured element).
        struct IsoParamsGpu
        {
            uint32_t dims[3];
            uint32_t maxTriangles;
            float origin[3];
            float cellSize;
            float iso;
            float pad[3];
        };
        static_assert(sizeof(IsoParamsGpu) == 48, "IsoParamsGpu must match the HLSL IsoParams layout");
        static_assert(sizeof(IsoParamsGpu) <= GpuIsoSurfaceExtractor::kParamsStrideBytes,
                      "IsoParamsGpu must fit one ring slot");
        static_assert(sizeof(Vertex) == 48, "the shader writes 48-byte vertices");

        bool CompilePipeline(IRhiDevice& device, const char* entry, RhiPipelineLayoutHandle layout,
                             RhiPipelineHandle& outBindable, std::string& outError)
        {
            std::vector<uint8_t> bytecode;
            if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc(
                    "IsoSurfaceMT", L"Compute/Fluid/IsoSurfaceMT_CS.hlsl", entry, "cs_6_0", bytecode)
                || bytecode.empty())
            {
                outError = std::string("GpuIsoSurfaceExtractor: failed to compile IsoSurfaceMT_CS.hlsl ") + entry;
                return false;
            }

            RhiShaderModuleDesc shaderDesc{};
            shaderDesc.bytecode = bytecode.data();
            shaderDesc.bytecodeSize = bytecode.size();
            shaderDesc.entryPoint = entry;
            shaderDesc.stage = RhiShaderStageFlags::Compute;
            if (!device.CreateRhiShaderModule(shaderDesc).IsValid())
            {
                outError = std::string("GpuIsoSurfaceExtractor: failed to create the shader module ") + entry;
                return false;
            }

            RhiComputePipelineDesc pipelineDesc{};
            pipelineDesc.layout = layout;
            pipelineDesc.shader = shaderDesc;
            const RhiPipelineHandle pipeline = device.CreateRhiComputePipeline(pipelineDesc);
            if (!pipeline.IsValid())
            {
                outError = std::string("GpuIsoSurfaceExtractor: failed to create the compute pipeline ") + entry;
                return false;
            }
            outBindable = device.GetBindablePipelineHandle(pipeline);
            if (!outBindable.IsValid())
            {
                outError = std::string("GpuIsoSurfaceExtractor: failed to resolve the bindable pipeline ") + entry;
                return false;
            }
            return true;
        }

        uint32_t GroupCount(uint32_t dim)
        {
            return (dim + 1 + kExtractThreadsPerAxis - 1) / kExtractThreadsPerAxis;
        }
    }

    GpuIsoSurfaceExtractor::~GpuIsoSurfaceExtractor()
    {
        Shutdown();
    }

    bool GpuIsoSurfaceExtractor::Initialize(IRhiDevice& device, uint32_t maxTriangles, uint32_t vertexBufferVertices,
                                            std::string& outError)
    {
        if (m_device != nullptr)
        {
            return true;
        }
        if (device.GetRhiBackendApi() != RhiBackendApi::DirectX12)
        {
            outError = "GpuIsoSurfaceExtractor: only the D3D12 backend is supported";
            return false;
        }
        if (maxTriangles == 0
            || static_cast<uint64_t>(vertexBufferVertices) < static_cast<uint64_t>(maxTriangles) * 3)
        {
            outError = "GpuIsoSurfaceExtractor: maxTriangles is zero or the vertex buffer is smaller than 3 * maxTriangles";
            return false;
        }

        RhiBindingRangeDesc bindings[kBindingCount]{};
        for (uint32_t i = 0; i < kBindingCount; ++i)
        {
            const bool srv = i < 2;
            bindings[i].type = srv ? RhiBindingType::ShaderResource : RhiBindingType::UnorderedAccess;
            bindings[i].visibility = RhiShaderStageFlags::Compute;
            bindings[i].baseRegister = srv ? i : i - 2;
            bindings[i].registerSpace = 0;
            bindings[i].descriptorCount = 1;
            bindings[i].inlineRootDescriptor = true;
            bindings[i].bufferResource = true;
        }

        RhiPipelineLayoutDesc layoutDesc{};
        layoutDesc.bindings = bindings;
        layoutDesc.bindingCount = kBindingCount;
        layoutDesc.allowInputAssembler = false;
        const RhiPipelineLayoutHandle layout = device.CreateRhiPipelineLayout(layoutDesc);
        if (!layout.IsValid())
        {
            outError = "GpuIsoSurfaceExtractor: failed to create the pipeline layout";
            return false;
        }

        m_layout = device.GetBindablePipelineLayoutHandle(layout);
        if (!m_layout.IsValid())
        {
            outError = "GpuIsoSurfaceExtractor: failed to resolve the bindable pipeline layout";
            Shutdown();
            return false;
        }
        if (!CompilePipeline(device, "ResetMain", layout, m_resetPipeline, outError)
            || !CompilePipeline(device, "ExtractMain", layout, m_extractPipeline, outError)
            || !CompilePipeline(device, "FinalizeMain", layout, m_finalizePipeline, outError))
        {
            Shutdown();
            return false;
        }

        m_device = &device;
        m_vertexBuffer = device.CreateRhiBuffer(
            MakeBufferDesc(static_cast<uint64_t>(vertexBufferVertices) * kVertexStrideBytes, kVertexStrideBytes,
                           RhiBufferUsageFlags::Vertex | RhiBufferUsageFlags::UnorderedAccess
                               | RhiBufferUsageFlags::CopySource,
                           RhiMemoryUsage::GpuOnly, RhiResourceState::UnorderedAccess),
            nullptr);
        if (!m_vertexBuffer.IsValid())
        {
            outError = "GpuIsoSurfaceExtractor: failed to create the vertex buffer";
            Shutdown();
            return false;
        }

        // No indirect-argument usage flag exists in RhiBufferUsageFlags; CrowdGpuCuller's args buffer does without.
        m_argsBuffer = device.CreateRhiBuffer(
            MakeBufferDesc(kArgsBufferBytes, 0,
                           RhiBufferUsageFlags::UnorderedAccess | RhiBufferUsageFlags::CopySource,
                           RhiMemoryUsage::GpuOnly, RhiResourceState::UnorderedAccess),
            nullptr);
        if (!m_argsBuffer.IsValid())
        {
            outError = "GpuIsoSurfaceExtractor: failed to create the args buffer";
            Shutdown();
            return false;
        }

        m_paramsRing = device.CreateRhiBuffer(
            MakeBufferDesc(static_cast<uint64_t>(kParamsRingSize) * kParamsStrideBytes, sizeof(IsoParamsGpu),
                           RhiBufferUsageFlags::ShaderResource | RhiBufferUsageFlags::Structured,
                           RhiMemoryUsage::CpuToGpu, RhiResourceState::ShaderResource),
            nullptr);
        if (!m_paramsRing.IsValid())
        {
            outError = "GpuIsoSurfaceExtractor: failed to create the params ring";
            Shutdown();
            return false;
        }

        m_vertexAddress = device.GetRhiBufferGpuAddress(m_vertexBuffer);
        m_argsAddress = device.GetRhiBufferGpuAddress(m_argsBuffer);
        m_paramsRingAddress = device.GetRhiBufferGpuAddress(m_paramsRing);
        if (m_vertexAddress == 0 || m_argsAddress == 0 || m_paramsRingAddress == 0)
        {
            outError = "GpuIsoSurfaceExtractor: failed to resolve GPU addresses";
            Shutdown();
            return false;
        }

        m_maxTriangles = maxTriangles;
        m_vertexBufferVertices = vertexBufferVertices;
        m_paramsRingCursor = 0;
        m_inDrawState = false;
        return true;
    }

    void GpuIsoSurfaceExtractor::Shutdown()
    {
        if (m_device != nullptr)
        {
            if (m_vertexBuffer.IsValid())
            {
                m_device->DestroyRhiResource(m_vertexBuffer);
            }
            if (m_argsBuffer.IsValid())
            {
                m_device->DestroyRhiResource(m_argsBuffer);
            }
            if (m_paramsRing.IsValid())
            {
                m_device->DestroyRhiResource(m_paramsRing);
            }
        }
        m_layout = {};
        m_resetPipeline = {};
        m_extractPipeline = {};
        m_finalizePipeline = {};
        m_vertexBuffer = {};
        m_vertexAddress = 0;
        m_argsBuffer = {};
        m_argsAddress = 0;
        m_paramsRing = {};
        m_paramsRingAddress = 0;
        m_paramsRingCursor = 0;
        m_maxTriangles = 0;
        m_vertexBufferVertices = 0;
        m_inDrawState = false;
        m_enabled = false;
        m_device = nullptr;
    }

    bool GpuIsoSurfaceExtractor::Record(IRhiCommandEncoder& encoder, const GpuIsoSurfaceInputs& inputs,
                                        std::string& outError)
    {
        if (m_device == nullptr)
        {
            outError = "GpuIsoSurfaceExtractor: not initialized";
            return false;
        }
        if (inputs.dims[0] == 0 || inputs.dims[1] == 0 || inputs.dims[2] == 0)
        {
            outError = "GpuIsoSurfaceExtractor: the grid dims are zero";
            return false;
        }
        if (inputs.densityState == 0)
        {
            outError = "GpuIsoSurfaceExtractor: the density buffer address is zero";
            return false;
        }
        if (!(m_iso > 0.0f))
        {
            outError = "GpuIsoSurfaceExtractor: iso must be > 0";
            return false;
        }

        IsoParamsGpu params{};
        std::memcpy(params.dims, inputs.dims, sizeof(params.dims));
        params.maxTriangles = m_maxTriangles;
        std::memcpy(params.origin, inputs.origin, sizeof(params.origin));
        params.cellSize = inputs.cellSize;
        params.iso = m_iso;

        const uint32_t slot = m_paramsRingCursor;
        if (!m_device->UpdateRhiBuffer(m_paramsRing, static_cast<uint64_t>(slot) * kParamsStrideBytes,
                                       &params, sizeof(IsoParamsGpu)))
        {
            outError = "GpuIsoSurfaceExtractor: failed to update the params ring";
            return false;
        }
        m_paramsRingCursor = (slot + 1) % kParamsRingSize;

        if (m_inDrawState)
        {
            RhiResourceTransitionDesc toUav[2]{};
            toUav[0].resource = m_vertexBuffer;
            toUav[0].before = RhiResourceState::VertexBuffer;
            toUav[0].after = RhiResourceState::UnorderedAccess;
            toUav[1].resource = m_argsBuffer;
            toUav[1].before = RhiResourceState::IndirectArgument;
            toUav[1].after = RhiResourceState::UnorderedAccess;
            encoder.TransitionResources(toUav, 2);
            m_inDrawState = false;
        }

        const RhiBufferHandle argsAndVertices[2] = { m_argsBuffer, m_vertexBuffer };

        encoder.BeginDebugLabel("IsoSurfaceMT");
        encoder.SetComputePipelineLayout(m_layout);
        encoder.SetComputeShaderResourceView(0, m_paramsRingAddress + static_cast<uint64_t>(slot) * kParamsStrideBytes);
        encoder.SetComputeShaderResourceView(1, inputs.densityState);
        encoder.SetComputeUnorderedAccessView(2, m_vertexAddress);
        encoder.SetComputeUnorderedAccessView(3, m_argsAddress);

        encoder.SetComputePipeline(m_resetPipeline);
        RhiDispatchDesc reset{};
        reset.groupCountX = 1;
        reset.groupCountY = 1;
        reset.groupCountZ = 1;
        encoder.Dispatch(reset);
        encoder.UavBarrier(&argsAndVertices[0], 1);

        encoder.SetComputePipeline(m_extractPipeline);
        RhiDispatchDesc extract{};
        extract.groupCountX = GroupCount(inputs.dims[0]);
        extract.groupCountY = GroupCount(inputs.dims[1]);
        extract.groupCountZ = GroupCount(inputs.dims[2]);
        encoder.Dispatch(extract);
        encoder.UavBarrier(argsAndVertices, 2);

        encoder.SetComputePipeline(m_finalizePipeline);
        RhiDispatchDesc finalize{};
        finalize.groupCountX = 1;
        finalize.groupCountY = 1;
        finalize.groupCountZ = 1;
        encoder.Dispatch(finalize);
        encoder.UavBarrier(&argsAndVertices[0], 1);

        RhiResourceTransitionDesc toDraw[2]{};
        toDraw[0].resource = m_vertexBuffer;
        toDraw[0].before = RhiResourceState::UnorderedAccess;
        toDraw[0].after = RhiResourceState::VertexBuffer;
        toDraw[1].resource = m_argsBuffer;
        toDraw[1].before = RhiResourceState::UnorderedAccess;
        toDraw[1].after = RhiResourceState::IndirectArgument;
        encoder.TransitionResources(toDraw, 2);
        encoder.EndDebugLabel();

        m_inDrawState = true;
        ++m_recordCount;
        return true;
    }

    bool GpuIsoSurfaceExtractor::ExtractNow(const GpuIsoSurfaceInputs& inputs, std::string& outError)
    {
        if (m_device == nullptr)
        {
            outError = "GpuIsoSurfaceExtractor: not initialized";
            return false;
        }

        std::unique_ptr<IRhiCommandEncoder> encoder = m_device->CreateCommandEncoder(RhiQueueType::Graphics);
        if (!encoder)
        {
            outError = "GpuIsoSurfaceExtractor: failed to create a command encoder";
            return false;
        }
        if (!Record(*encoder, inputs, outError))
        {
            return false;
        }
        if (!m_device->SubmitCommandEncoder(*encoder, RhiQueueType::Graphics))
        {
            outError = "GpuIsoSurfaceExtractor: failed to submit the command encoder";
            return false;
        }
        if (!m_device->WaitForRhiIdle())
        {
            outError = "GpuIsoSurfaceExtractor: waiting for the GPU failed";
            return false;
        }
        return true;
    }

    bool GpuIsoSurfaceExtractor::ReadCounts(uint32_t& outWritten, uint32_t& outRequested, std::string& outError)
    {
        outWritten = 0;
        outRequested = 0;
        if (m_device == nullptr)
        {
            outError = "GpuIsoSurfaceExtractor: not initialized";
            return false;
        }
        if (!m_device->WaitForRhiIdle())
        {
            outError = "GpuIsoSurfaceExtractor: waiting for the GPU failed";
            return false;
        }

        BufferGuard guard(*m_device);
        const RhiBufferHandle readbackBuffer = guard.Create(
            MakeBufferDesc(kArgsBufferBytes, 0, RhiBufferUsageFlags::CopyDest,
                           RhiMemoryUsage::GpuToCpu, RhiResourceState::CopyDest),
            nullptr);
        if (!readbackBuffer.IsValid())
        {
            outError = "GpuIsoSurfaceExtractor: failed to create the readback buffer";
            return false;
        }

        std::unique_ptr<IRhiCommandEncoder> encoder = m_device->CreateCommandEncoder(RhiQueueType::Graphics);
        if (!encoder)
        {
            outError = "GpuIsoSurfaceExtractor: failed to create a command encoder";
            return false;
        }

        const RhiResourceState restState = m_inDrawState ? RhiResourceState::IndirectArgument
                                                         : RhiResourceState::UnorderedAccess;
        encoder->BeginDebugLabel("IsoSurfaceMT.ReadCounts");
        RhiResourceTransitionDesc toCopy{};
        toCopy.resource = m_argsBuffer;
        toCopy.before = restState;
        toCopy.after = RhiResourceState::CopySource;
        encoder->TransitionResources(&toCopy, 1);

        RhiBufferCopyDesc copy{};
        copy.source = m_argsBuffer;
        copy.destination = readbackBuffer;
        copy.sizeInBytes = kArgsBufferBytes;
        encoder->CopyBuffer(copy);

        RhiResourceTransitionDesc toRest{};
        toRest.resource = m_argsBuffer;
        toRest.before = RhiResourceState::CopySource;
        toRest.after = restState;
        encoder->TransitionResources(&toRest, 1);
        encoder->EndDebugLabel();

        if (!m_device->SubmitCommandEncoder(*encoder, RhiQueueType::Graphics))
        {
            outError = "GpuIsoSurfaceExtractor: failed to submit the command encoder";
            return false;
        }
        if (!m_device->WaitForRhiIdle())
        {
            outError = "GpuIsoSurfaceExtractor: waiting for the GPU failed";
            return false;
        }

        uint32_t args[kArgsBufferBytes / sizeof(uint32_t)]{};
        if (!m_device->ReadRhiBuffer(readbackBuffer, 0, args, kArgsBufferBytes))
        {
            outError = "GpuIsoSurfaceExtractor: failed to read back the args";
            return false;
        }
        outRequested = args[kCounterOffsetBytes / sizeof(uint32_t)];
        outWritten = (std::min)(outRequested, m_maxTriangles);
        return true;
    }

    bool GpuIsoSurfaceExtractor::ReadVertices(uint32_t triangles, std::vector<Vertex>& outVertices,
                                              std::string& outError)
    {
        outVertices.clear();
        if (m_device == nullptr)
        {
            outError = "GpuIsoSurfaceExtractor: not initialized";
            return false;
        }
        triangles = (std::min)(triangles, m_maxTriangles);
        if (triangles == 0)
        {
            return true;
        }
        if (!m_device->WaitForRhiIdle())
        {
            outError = "GpuIsoSurfaceExtractor: waiting for the GPU failed";
            return false;
        }

        const uint64_t vertexCount = static_cast<uint64_t>(triangles) * 3;
        const uint64_t bytes = vertexCount * kVertexStrideBytes;

        BufferGuard guard(*m_device);
        const RhiBufferHandle readbackBuffer = guard.Create(
            MakeBufferDesc(bytes, 0, RhiBufferUsageFlags::CopyDest,
                           RhiMemoryUsage::GpuToCpu, RhiResourceState::CopyDest),
            nullptr);
        if (!readbackBuffer.IsValid())
        {
            outError = "GpuIsoSurfaceExtractor: failed to create the readback buffer";
            return false;
        }

        std::unique_ptr<IRhiCommandEncoder> encoder = m_device->CreateCommandEncoder(RhiQueueType::Graphics);
        if (!encoder)
        {
            outError = "GpuIsoSurfaceExtractor: failed to create a command encoder";
            return false;
        }

        const RhiResourceState restState = m_inDrawState ? RhiResourceState::VertexBuffer
                                                         : RhiResourceState::UnorderedAccess;
        encoder->BeginDebugLabel("IsoSurfaceMT.ReadVertices");
        RhiResourceTransitionDesc toCopy{};
        toCopy.resource = m_vertexBuffer;
        toCopy.before = restState;
        toCopy.after = RhiResourceState::CopySource;
        encoder->TransitionResources(&toCopy, 1);

        RhiBufferCopyDesc copy{};
        copy.source = m_vertexBuffer;
        copy.destination = readbackBuffer;
        copy.sizeInBytes = bytes;
        encoder->CopyBuffer(copy);

        RhiResourceTransitionDesc toRest{};
        toRest.resource = m_vertexBuffer;
        toRest.before = RhiResourceState::CopySource;
        toRest.after = restState;
        encoder->TransitionResources(&toRest, 1);
        encoder->EndDebugLabel();

        if (!m_device->SubmitCommandEncoder(*encoder, RhiQueueType::Graphics))
        {
            outError = "GpuIsoSurfaceExtractor: failed to submit the command encoder";
            return false;
        }
        if (!m_device->WaitForRhiIdle())
        {
            outError = "GpuIsoSurfaceExtractor: waiting for the GPU failed";
            return false;
        }

        outVertices.resize(static_cast<size_t>(vertexCount));
        if (!m_device->ReadRhiBuffer(readbackBuffer, 0, outVertices.data(), bytes))
        {
            outVertices.clear();
            outError = "GpuIsoSurfaceExtractor: failed to read back the vertices";
            return false;
        }
        return true;
    }
}
