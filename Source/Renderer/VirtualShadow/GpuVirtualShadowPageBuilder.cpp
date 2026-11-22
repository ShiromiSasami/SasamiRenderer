#include "Renderer/VirtualShadow/GpuVirtualShadowPageBuilder.h"

#include "Renderer/VirtualShadow/VirtualShadowClipmap.h"
#include "Renderer/VirtualShadow/VirtualShadowPageMarker.h"
#include "Renderer/Resources/ShaderCompilationService.h"
#include "Renderer/Voxel/GpuVoxelBuffers.h"

#include <algorithm>
#include <cstring>
#include <memory>

namespace SasamiEngine::Render::VirtualShadow
{
    namespace
    {
        using namespace Voxel::GpuVoxelBuffers;

        constexpr uint32_t kGroupSize = 8;
        constexpr uint32_t kCounterCount = 4;
        constexpr uint32_t kMaxDimension = 8192;

        // Root parameter order of the pipeline layout (t0, t1, t2, u0, u1, u2).
        enum RootSlot : uint32_t
        {
            ROOT_PARAMS = 0,
            ROOT_LEVELS,
            ROOT_DEPTH,
            ROOT_FLAGS,
            ROOT_PAGE_TABLE,
            ROOT_COUNTERS,
            ROOT_COUNT,
        };

        // Mirrors VsmPageParams in VirtualShadowPages_CS.hlsl (structured element).
        struct VsmPageParamsGpu
        {
            float invViewProjection[16];
            float cameraPosInvWidth[4];
            float rightInvHeight[4];
            float upFootprintScaleSq[4];
            float forwardHalfInvDepthRange[4];
            uint32_t width;
            uint32_t height;
            uint32_t levelCount;
            uint32_t filterTexels;
            int32_t firstLevel;
            int32_t lastLevel;
            uint32_t poolPageCount;
            uint32_t pad0;
        };
        static_assert(sizeof(VsmPageParamsGpu) == 160, "VsmPageParamsGpu must match the HLSL VsmPageParams layout");

        bool CompilePipeline(IRhiDevice& device, RhiPipelineLayoutHandle layout, const char* entry,
                             RhiPipelineHandle& outBindable, std::string& outError)
        {
            std::vector<uint8_t> bytecode;
            if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc(
                    "VirtualShadowPages", L"Compute/Shadow/VirtualShadowPages_CS.hlsl", entry, "cs_6_0", bytecode)
                || bytecode.empty())
            {
                outError = std::string("GpuVirtualShadowPageBuilder: failed to compile VirtualShadowPages_CS.hlsl ") + entry;
                return false;
            }

            RhiShaderModuleDesc shaderDesc{};
            shaderDesc.bytecode = bytecode.data();
            shaderDesc.bytecodeSize = bytecode.size();
            shaderDesc.entryPoint = entry;
            shaderDesc.stage = RhiShaderStageFlags::Compute;
            if (!device.CreateRhiShaderModule(shaderDesc).IsValid())
            {
                outError = std::string("GpuVirtualShadowPageBuilder: failed to create the shader module ") + entry;
                return false;
            }

            RhiComputePipelineDesc pipelineDesc{};
            pipelineDesc.layout = layout;
            pipelineDesc.shader = shaderDesc;
            const RhiPipelineHandle pipeline = device.CreateRhiComputePipeline(pipelineDesc);
            if (!pipeline.IsValid())
            {
                outError = std::string("GpuVirtualShadowPageBuilder: failed to create the compute pipeline ") + entry;
                return false;
            }
            outBindable = device.GetBindablePipelineHandle(pipeline);
            if (!outBindable.IsValid())
            {
                outError = std::string("GpuVirtualShadowPageBuilder: failed to resolve the bindable pipeline ") + entry;
                return false;
            }
            return true;
        }

        bool ReadBack(IRhiDevice& device, BufferGuard& guard, IRhiCommandEncoder& encoder, RhiBufferHandle source,
                      uint64_t bytes, RhiBufferHandle& outReadback)
        {
            outReadback = guard.Create(MakeBufferDesc(bytes, 0, RhiBufferUsageFlags::CopyDest,
                                                      RhiMemoryUsage::GpuToCpu, RhiResourceState::CopyDest),
                                       nullptr);
            if (!outReadback.IsValid())
            {
                return false;
            }
            RhiResourceTransitionDesc toCopy{};
            toCopy.resource = source;
            toCopy.before = RhiResourceState::UnorderedAccess;
            toCopy.after = RhiResourceState::CopySource;
            encoder.TransitionResources(&toCopy, 1);
            RhiBufferCopyDesc copy{};
            copy.source = source;
            copy.destination = outReadback;
            copy.sizeInBytes = bytes;
            encoder.CopyBuffer(copy);
            (void)device;
            return true;
        }
    }

    bool GpuVirtualShadowPageBuilder::Initialize(IRhiDevice& device, std::string& outError)
    {
        if (m_device != nullptr)
        {
            return true;
        }
        if (device.GetRhiBackendApi() != RhiBackendApi::DirectX12)
        {
            outError = "GpuVirtualShadowPageBuilder: only the D3D12 backend is supported";
            return false;
        }

        RhiBindingRangeDesc bindings[ROOT_COUNT]{};
        for (uint32_t i = 0; i < ROOT_COUNT; ++i)
        {
            const bool srv = i < ROOT_FLAGS;
            bindings[i].type = srv ? RhiBindingType::ShaderResource : RhiBindingType::UnorderedAccess;
            bindings[i].visibility = RhiShaderStageFlags::Compute;
            bindings[i].baseRegister = srv ? i : i - ROOT_FLAGS;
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
            outError = "GpuVirtualShadowPageBuilder: failed to create the pipeline layout";
            return false;
        }
        m_layout = device.GetBindablePipelineLayoutHandle(layout);
        if (!m_layout.IsValid())
        {
            outError = "GpuVirtualShadowPageBuilder: failed to resolve the bindable pipeline layout";
            Shutdown();
            return false;
        }
        if (!CompilePipeline(device, layout, "CSMark", m_markPipeline, outError) ||
            !CompilePipeline(device, layout, "CSAllocate", m_allocatePipeline, outError))
        {
            Shutdown();
            return false;
        }
        m_device = &device;
        return true;
    }

    void GpuVirtualShadowPageBuilder::Shutdown()
    {
        m_layout = {};
        m_markPipeline = {};
        m_allocatePipeline = {};
        m_device = nullptr;
    }

    bool GpuVirtualShadowPageBuilder::BuildAndReadback(const PageMarkingInput& input, const VirtualShadowClipmap& clipmap,
                                                       GpuPageBuildResult& outResult, std::string& outError)
    {
        if (m_device == nullptr)
        {
            outError = "GpuVirtualShadowPageBuilder: not initialized";
            return false;
        }
        if (!input.depth || !input.invViewProjection || !input.cameraPos)
        {
            outError = "GpuVirtualShadowPageBuilder: incomplete input";
            return false;
        }
        if (input.width < 1 || input.width > kMaxDimension || input.height < 1 || input.height > kMaxDimension)
        {
            outError = "GpuVirtualShadowPageBuilder: width/height must be in 1..8192";
            return false;
        }
        const VirtualShadowSettings& settings = clipmap.Settings();
        const std::vector<ClipmapLevel>& levels = clipmap.Levels();
        if (levels.empty())
        {
            outError = "GpuVirtualShadowPageBuilder: clipmap has no levels";
            return false;
        }

        VsmPageParamsGpu params{};
        std::memcpy(params.invViewProjection, input.invViewProjection, sizeof(params.invViewProjection));
        for (int k = 0; k < 3; ++k)
        {
            params.cameraPosInvWidth[k] = input.cameraPos[k];
            params.rightInvHeight[k] = clipmap.LightRight()[k];
            params.upFootprintScaleSq[k] = clipmap.LightUp()[k];
            params.forwardHalfInvDepthRange[k] = clipmap.LightForward()[k];
        }
        // Same reciprocals MarkVisiblePages computes on the CPU (no GPU division).
        params.cameraPosInvWidth[3] = 1.0f / static_cast<float>(input.width);
        params.rightInvHeight[3] = 1.0f / static_cast<float>(input.height);
        params.upFootprintScaleSq[3] = clipmap.FootprintScaleSq();
        params.forwardHalfInvDepthRange[3] = clipmap.HalfInvDepthRange();
        params.width = input.width;
        params.height = input.height;
        params.levelCount = static_cast<uint32_t>(levels.size());
        params.filterTexels = settings.filterTexels;
        params.firstLevel = settings.firstLevel;
        params.lastLevel = settings.lastLevel;
        params.poolPageCount = settings.PoolPageCount();

        std::vector<float> levelData(levels.size() * 4);
        for (size_t i = 0; i < levels.size(); ++i)
        {
            levelData[i * 4 + 0] = levels[i].center[0];
            levelData[i * 4 + 1] = levels[i].center[1];
            levelData[i * 4 + 2] = levels[i].center[2];
            levelData[i * 4 + 3] = levels[i].halfInvRadius;
        }

        const size_t entryCount = levels.size() * PAGES_PER_LEVEL;
        const uint64_t entryBytes = static_cast<uint64_t>(entryCount) * sizeof(uint32_t);
        const uint64_t depthBytes = static_cast<uint64_t>(input.width) * input.height * sizeof(float);
        const std::vector<uint32_t> zeros(entryCount, 0u);
        const uint32_t counterInit[kCounterCount] = {};

        BufferGuard guard(*m_device);
        const RhiBufferUsageFlags srvUsage = RhiBufferUsageFlags::ShaderResource | RhiBufferUsageFlags::Structured;
        const RhiBufferUsageFlags uavUsage = RhiBufferUsageFlags::UnorderedAccess | RhiBufferUsageFlags::CopySource
                                             | RhiBufferUsageFlags::Structured;
        const RhiBufferHandle paramsBuffer = guard.Create(
            MakeBufferDesc(sizeof(params), sizeof(params), srvUsage, RhiMemoryUsage::GpuOnly, RhiResourceState::ShaderResource),
            &params);
        const RhiBufferHandle levelBuffer = guard.Create(
            MakeBufferDesc(levelData.size() * sizeof(float), 4 * sizeof(float), srvUsage, RhiMemoryUsage::GpuOnly,
                           RhiResourceState::ShaderResource),
            levelData.data());
        const RhiBufferHandle depthBuffer = guard.Create(
            MakeBufferDesc(depthBytes, sizeof(float), srvUsage, RhiMemoryUsage::GpuOnly, RhiResourceState::ShaderResource),
            input.depth);
        const RhiBufferHandle flagBuffer = guard.Create(
            MakeBufferDesc(entryBytes, sizeof(uint32_t), uavUsage, RhiMemoryUsage::GpuOnly, RhiResourceState::UnorderedAccess),
            zeros.data());
        const RhiBufferHandle tableBuffer = guard.Create(
            MakeBufferDesc(entryBytes, sizeof(uint32_t), uavUsage, RhiMemoryUsage::GpuOnly, RhiResourceState::UnorderedAccess),
            zeros.data());
        const RhiBufferHandle counterBuffer = guard.Create(
            MakeBufferDesc(sizeof(counterInit), sizeof(uint32_t), uavUsage, RhiMemoryUsage::GpuOnly,
                           RhiResourceState::UnorderedAccess),
            counterInit);
        if (!paramsBuffer.IsValid() || !levelBuffer.IsValid() || !depthBuffer.IsValid() || !flagBuffer.IsValid() ||
            !tableBuffer.IsValid() || !counterBuffer.IsValid())
        {
            outError = "GpuVirtualShadowPageBuilder: failed to create buffers";
            return false;
        }

        const RhiGpuAddress addresses[ROOT_COUNT] = {
            m_device->GetRhiBufferGpuAddress(paramsBuffer), m_device->GetRhiBufferGpuAddress(levelBuffer),
            m_device->GetRhiBufferGpuAddress(depthBuffer), m_device->GetRhiBufferGpuAddress(flagBuffer),
            m_device->GetRhiBufferGpuAddress(tableBuffer), m_device->GetRhiBufferGpuAddress(counterBuffer),
        };
        for (RhiGpuAddress address : addresses)
        {
            if (address == 0)
            {
                outError = "GpuVirtualShadowPageBuilder: failed to resolve GPU addresses";
                return false;
            }
        }

        std::unique_ptr<IRhiCommandEncoder> encoder = m_device->CreateCommandEncoder(RhiQueueType::Graphics);
        if (!encoder)
        {
            outError = "GpuVirtualShadowPageBuilder: failed to create a command encoder";
            return false;
        }

        encoder->BeginDebugLabel("VirtualShadow.Pages");
        encoder->SetComputePipelineLayout(m_layout);
        for (uint32_t slot = ROOT_PARAMS; slot < ROOT_FLAGS; ++slot)
        {
            encoder->SetComputeShaderResourceView(slot, addresses[slot]);
        }
        for (uint32_t slot = ROOT_FLAGS; slot < ROOT_COUNT; ++slot)
        {
            encoder->SetComputeUnorderedAccessView(slot, addresses[slot]);
        }
        encoder->SetComputePipeline(m_markPipeline);
        RhiDispatchDesc mark{};
        mark.groupCountX = (input.width + kGroupSize - 1) / kGroupSize;
        mark.groupCountY = (input.height + kGroupSize - 1) / kGroupSize;
        mark.groupCountZ = 1;
        encoder->Dispatch(mark);
        const RhiBufferHandle marked[] = { flagBuffer, counterBuffer };
        encoder->UavBarrier(marked, 2);

        encoder->SetComputePipeline(m_allocatePipeline);
        RhiDispatchDesc allocate{};
        allocate.groupCountX = 1;
        allocate.groupCountY = 1;
        allocate.groupCountZ = 1;
        encoder->Dispatch(allocate);
        const RhiBufferHandle allocated[] = { tableBuffer, counterBuffer };
        encoder->UavBarrier(allocated, 2);

        RhiBufferHandle flagReadback{};
        RhiBufferHandle tableReadback{};
        RhiBufferHandle counterReadback{};
        if (!ReadBack(*m_device, guard, *encoder, flagBuffer, entryBytes, flagReadback) ||
            !ReadBack(*m_device, guard, *encoder, tableBuffer, entryBytes, tableReadback) ||
            !ReadBack(*m_device, guard, *encoder, counterBuffer, sizeof(counterInit), counterReadback))
        {
            outError = "GpuVirtualShadowPageBuilder: failed to create readback buffers";
            return false;
        }
        encoder->EndDebugLabel();

        if (!m_device->SubmitCommandEncoder(*encoder, RhiQueueType::Graphics))
        {
            outError = "GpuVirtualShadowPageBuilder: failed to submit the command encoder";
            return false;
        }
        if (!m_device->WaitForRhiIdle())
        {
            outError = "GpuVirtualShadowPageBuilder: waiting for the GPU failed";
            return false;
        }

        outResult.flags.resize(entryCount);
        outResult.pageTable.resize(entryCount);
        uint32_t counters[kCounterCount] = {};
        if (!m_device->ReadRhiBuffer(flagReadback, 0, outResult.flags.data(), entryBytes) ||
            !m_device->ReadRhiBuffer(tableReadback, 0, outResult.pageTable.data(), entryBytes) ||
            !m_device->ReadRhiBuffer(counterReadback, 0, counters, sizeof(counters)))
        {
            outError = "GpuVirtualShadowPageBuilder: failed to read back";
            return false;
        }
        outResult.geometryPixels = counters[0];
        outResult.outOfRangePixels = counters[1];
        outResult.requested = counters[2];
        outResult.mapped = counters[3];
        return true;
    }
}
