#include "Renderer/SurfaceCache/GpuSurfaceCacheSunLighter.h"

#include "Renderer/Resources/ShaderCompilationService.h"
#include "Renderer/RHI/RhiBufferHelpers.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace SasamiEngine::inline Renderer::SurfaceCache
{
    namespace
    {
        using namespace RHI::RhiBufferHelpers;

        // t0..t5 = SWRT BVH (SWRT_Bindings.hlsli), t6 samples, t7 params, u0 visibility.
        constexpr uint32_t kBvhBindings = 6;
        constexpr uint32_t kSamplesBinding = 6;
        constexpr uint32_t kParamsBinding = 7;
        constexpr uint32_t kOutputBinding = 8;
        constexpr uint32_t kBindingCount = 9;
        constexpr uint32_t kGroupSize = 64;

        // Mirrors SurfaceCacheSunParams in SurfaceCacheSunShadow_CS.hlsl (structured element).
        struct SurfaceCacheSunParamsGpu
        {
            float toSun[3];
            float normalBias;
            float maxDistance;
            uint32_t count;
            uint32_t pad0;
            uint32_t pad1;
        };
        static_assert(sizeof(SurfaceCacheSunParamsGpu) == 32, "must match the HLSL SurfaceCacheSunParams");

        bool CompilePipeline(IRhiDevice& device, RhiPipelineLayoutHandle layout,
                             RhiPipelineHandle& outBindable, std::string& outError)
        {
            const char* entry = "CSMain";
            std::vector<uint8_t> bytecode;
            if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc(
                    "SurfaceCacheSunShadow", L"RayTracing/SurfaceCache/SurfaceCacheSunShadow_CS.hlsl", entry, "cs_6_0", bytecode)
                || bytecode.empty())
            {
                outError = "GpuSurfaceCacheSunLighter: failed to compile SurfaceCacheSunShadow_CS.hlsl";
                return false;
            }

            RhiShaderModuleDesc shaderDesc{};
            shaderDesc.bytecode = bytecode.data();
            shaderDesc.bytecodeSize = bytecode.size();
            shaderDesc.entryPoint = entry;
            shaderDesc.stage = RhiShaderStageFlags::Compute;
            if (!device.CreateRhiShaderModule(shaderDesc).IsValid())
            {
                outError = "GpuSurfaceCacheSunLighter: failed to create the shader module";
                return false;
            }

            RhiComputePipelineDesc pipelineDesc{};
            pipelineDesc.layout = layout;
            pipelineDesc.shader = shaderDesc;
            const RhiPipelineHandle pipeline = device.CreateRhiComputePipeline(pipelineDesc);
            if (!pipeline.IsValid())
            {
                outError = "GpuSurfaceCacheSunLighter: failed to create the compute pipeline";
                return false;
            }
            outBindable = device.GetBindablePipelineHandle(pipeline);
            if (!outBindable.IsValid())
            {
                outError = "GpuSurfaceCacheSunLighter: failed to resolve the bindable pipeline";
                return false;
            }
            return true;
        }
    }

    bool GpuSurfaceCacheSunLighter::Initialize(IRhiDevice& device, std::string& outError)
    {
        if (m_device != nullptr)
        {
            return true;
        }
        if (device.GetRhiBackendApi() != RhiBackendApi::DirectX12)
        {
            outError = "GpuSurfaceCacheSunLighter: only the D3D12 backend is supported";
            return false;
        }

        RhiBindingRangeDesc bindings[kBindingCount]{};
        for (uint32_t i = 0; i < kBindingCount; ++i)
        {
            const bool output = i == kOutputBinding;
            bindings[i].type = output ? RhiBindingType::UnorderedAccess : RhiBindingType::ShaderResource;
            bindings[i].visibility = RhiShaderStageFlags::Compute;
            bindings[i].baseRegister = output ? 0 : i;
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
            outError = "GpuSurfaceCacheSunLighter: failed to create the pipeline layout";
            return false;
        }

        m_layout = device.GetBindablePipelineLayoutHandle(layout);
        if (!m_layout.IsValid())
        {
            outError = "GpuSurfaceCacheSunLighter: failed to resolve the bindable pipeline layout";
            Shutdown();
            return false;
        }
        if (!CompilePipeline(device, layout, m_pipeline, outError))
        {
            Shutdown();
            return false;
        }

        m_device = &device;
        return true;
    }

    void GpuSurfaceCacheSunLighter::Shutdown()
    {
        m_layout = {};
        m_pipeline = {};
        m_device = nullptr;
    }

    bool GpuSurfaceCacheSunLighter::Trace(const SurfaceCacheBvhAddresses& bvh,
                                          const std::vector<SurfaceCacheTexelSampleGpu>& samples,
                                          const float toSun[3], float normalBias, float maxDistance,
                                          uint32_t samplesPerSubmit,
                                          std::vector<uint32_t>& outVisible, uint32_t& outSubmits,
                                          std::string& outError)
    {
        outSubmits = 0;
        outVisible.assign(samples.size(), 0u);
        if (m_device == nullptr)
        {
            outError = "GpuSurfaceCacheSunLighter: not initialized";
            return false;
        }
        const RhiGpuAddress bvhAddresses[kBvhBindings] = {
            bvh.bvhNodes, bvh.triangles, bvh.meshInfo, bvh.instances, bvh.tlasNodes, bvh.materials,
        };
        for (RhiGpuAddress address : bvhAddresses)
        {
            if (address == 0)
            {
                outError = "GpuSurfaceCacheSunLighter: a BVH buffer address is null";
                return false;
            }
        }
        if (samples.empty())
        {
            return true;
        }
        const size_t chunkSize = (std::max)(static_cast<size_t>(kGroupSize), static_cast<size_t>(samplesPerSubmit));

        for (size_t first = 0; first < samples.size(); first += chunkSize)
        {
            const uint32_t count = static_cast<uint32_t>((std::min)(chunkSize, samples.size() - first));

            SurfaceCacheSunParamsGpu params{};
            params.toSun[0] = toSun[0];
            params.toSun[1] = toSun[1];
            params.toSun[2] = toSun[2];
            params.normalBias = normalBias;
            params.maxDistance = maxDistance;
            params.count = count;

            const uint64_t sampleBytes = static_cast<uint64_t>(count) * sizeof(SurfaceCacheTexelSampleGpu);
            const uint64_t outputBytes = static_cast<uint64_t>(count) * sizeof(uint32_t);

            BufferGuard guard(*m_device);
            const RhiBufferHandle sampleBuffer = guard.Create(
                MakeBufferDesc(sampleBytes, sizeof(SurfaceCacheTexelSampleGpu),
                               RhiBufferUsageFlags::ShaderResource | RhiBufferUsageFlags::Structured,
                               RhiMemoryUsage::GpuOnly, RhiResourceState::ShaderResource),
                samples.data() + first);
            const RhiBufferHandle paramsBuffer = guard.Create(
                MakeBufferDesc(sizeof(params), sizeof(params),
                               RhiBufferUsageFlags::ShaderResource | RhiBufferUsageFlags::Structured,
                               RhiMemoryUsage::GpuOnly, RhiResourceState::ShaderResource),
                &params);
            const RhiBufferHandle outputBuffer = guard.Create(
                MakeBufferDesc(outputBytes, sizeof(uint32_t),
                               RhiBufferUsageFlags::UnorderedAccess | RhiBufferUsageFlags::CopySource
                                   | RhiBufferUsageFlags::Structured,
                               RhiMemoryUsage::GpuOnly, RhiResourceState::UnorderedAccess),
                nullptr);
            const RhiBufferHandle readbackBuffer = guard.Create(
                MakeBufferDesc(outputBytes, 0, RhiBufferUsageFlags::CopyDest,
                               RhiMemoryUsage::GpuToCpu, RhiResourceState::CopyDest),
                nullptr);
            if (!sampleBuffer.IsValid() || !paramsBuffer.IsValid() || !outputBuffer.IsValid() || !readbackBuffer.IsValid())
            {
                outError = "GpuSurfaceCacheSunLighter: failed to create the chunk buffers";
                return false;
            }
            const RhiGpuAddress sampleAddress = m_device->GetRhiBufferGpuAddress(sampleBuffer);
            const RhiGpuAddress paramsAddress = m_device->GetRhiBufferGpuAddress(paramsBuffer);
            const RhiGpuAddress outputAddress = m_device->GetRhiBufferGpuAddress(outputBuffer);
            if (sampleAddress == 0 || paramsAddress == 0 || outputAddress == 0)
            {
                outError = "GpuSurfaceCacheSunLighter: failed to resolve GPU addresses";
                return false;
            }

            std::unique_ptr<IRhiCommandEncoder> encoder = m_device->CreateCommandEncoder(RhiQueueType::Graphics);
            if (!encoder)
            {
                outError = "GpuSurfaceCacheSunLighter: failed to create a command encoder";
                return false;
            }

            encoder->BeginDebugLabel("SurfaceCache.SunShadow");
            encoder->SetComputePipelineLayout(m_layout);
            encoder->SetComputePipeline(m_pipeline);
            for (uint32_t i = 0; i < kBvhBindings; ++i)
            {
                encoder->SetComputeShaderResourceView(i, bvhAddresses[i]);
            }
            encoder->SetComputeShaderResourceView(kSamplesBinding, sampleAddress);
            encoder->SetComputeShaderResourceView(kParamsBinding, paramsAddress);
            encoder->SetComputeUnorderedAccessView(kOutputBinding, outputAddress);
            RhiDispatchDesc dispatch{};
            dispatch.groupCountX = (count + kGroupSize - 1) / kGroupSize;
            dispatch.groupCountY = 1;
            dispatch.groupCountZ = 1;
            encoder->Dispatch(dispatch);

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
                outError = "GpuSurfaceCacheSunLighter: failed to submit the command encoder";
                return false;
            }
            ++outSubmits;
            if (!m_device->WaitForRhiIdle())
            {
                outError = "GpuSurfaceCacheSunLighter: waiting for the GPU failed";
                return false;
            }
            if (!m_device->ReadRhiBuffer(readbackBuffer, 0, outVisible.data() + first, outputBytes))
            {
                outError = "GpuSurfaceCacheSunLighter: failed to read back the visibility";
                return false;
            }
        }
        return true;
    }
}
