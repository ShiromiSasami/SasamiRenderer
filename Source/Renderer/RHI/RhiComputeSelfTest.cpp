#include "Renderer/RHI/RhiComputeSelfTest.h"

#include "Renderer/RHI/RhiBufferHelpers.h"
#include "Renderer/RHI/RhiComputeShaderSource.h"

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::inline Renderer::RHI
{
    namespace
    {
        using namespace RhiBufferHelpers;

        constexpr uint32_t kElementCount = 1000; // not a multiple of the 64-thread group: tests the bound check
        constexpr uint32_t kScale = 5;
        constexpr uint32_t kBindingCount = 4;

        // Mirrors RhiComputeSelfTestParams in RhiComputeSelfTest_CS.hlsl.
        struct SelfTestParams
        {
            uint32_t count;
            uint32_t scale;
            uint32_t pad0;
            uint32_t pad1;
        };
        static_assert(sizeof(SelfTestParams) == 16, "SelfTestParams must match the HLSL layout");

        // Pipeline objects are created once per device and kept: the RHI has no destroy call for
        // layouts and pipelines, so recreating them per run would leak.
        struct SelfTestPipeline
        {
            IRhiDevice* device = nullptr;
            RhiPipelineLayoutHandle layout{};
            RhiPipelineHandle pipeline{};
            RhiDescriptorAllocation descriptors{};
        };

        const char* BackendName(RhiBackendApi api)
        {
            switch (api) {
            case RhiBackendApi::DirectX12: return "dx12";
            case RhiBackendApi::Vulkan: return "vulkan";
            case RhiBackendApi::DirectX11: return "dx11";
            case RhiBackendApi::OpenGL: return "opengl";
            default: return "unknown";
            }
        }

        bool CreatePipeline(IRhiDevice& device, SelfTestPipeline& out, std::string& outError)
        {
            std::vector<uint8_t> code;
            if (!LoadRhiComputeShader(device.GetRhiBackendApi(), L"Compute/RhiComputeSelfTest_CS.hlsl", "CSMain",
                                      code, outError)) {
                return false;
            }
            RhiShaderModuleDesc shader{};
            shader.bytecode = code.data();
            shader.bytecodeSize = code.size();
            shader.entryPoint = "CSMain";
            shader.stage = RhiShaderStageFlags::Compute;

            // Slots 0..3 are t0, t1, u0, u1: the registers repeat, so a backend that binds by slot
            // number puts the UAVs at u2/u3 and the test fails.
            RhiBindingRangeDesc bindings[kBindingCount]{};
            for (uint32_t i = 0; i < kBindingCount; ++i) {
                bindings[i].type = i < 2 ? RhiBindingType::ShaderResource : RhiBindingType::UnorderedAccess;
                bindings[i].visibility = RhiShaderStageFlags::Compute;
                bindings[i].baseRegister = i % 2;
                bindings[i].descriptorCount = 1;
                bindings[i].bufferResource = true;
            }
            RhiPipelineLayoutDesc layoutDesc{};
            layoutDesc.bindings = bindings;
            layoutDesc.bindingCount = kBindingCount;
            layoutDesc.allowInputAssembler = false;
            const RhiPipelineLayoutHandle layout = device.CreateRhiPipelineLayout(layoutDesc);
            if (!layout.IsValid()) {
                outError = "failed to create the pipeline layout";
                return false;
            }
            RhiComputePipelineDesc pipelineDesc{};
            pipelineDesc.layout = layout;
            pipelineDesc.shader = shader;
            const RhiPipelineHandle pipeline = device.CreateRhiComputePipeline(pipelineDesc);
            if (!pipeline.IsValid()) {
                outError = "failed to create the compute pipeline";
                return false;
            }
            out.layout = device.GetBindablePipelineLayoutHandle(layout);
            out.pipeline = device.GetBindablePipelineHandle(pipeline);
            out.descriptors = device.AllocateRhiDescriptors(RhiDescriptorHeapType::CbvSrvUav, kBindingCount, true);
            if (!out.layout.IsValid() || !out.pipeline.IsValid() || !out.descriptors.IsValid()) {
                outError = "failed to resolve bindable handles or allocate descriptors";
                return false;
            }
            out.device = &device;
            return true;
        }

        std::string Run(IRhiDevice& device, const SelfTestPipeline& state)
        {
            std::vector<uint32_t> input(kElementCount);
            std::vector<uint32_t> expected(kElementCount);
            uint32_t expectedSum = 0;
            for (uint32_t i = 0; i < kElementCount; ++i) {
                input[i] = i * 7u + 3u;
                expected[i] = input[i] * kScale + i;
                expectedSum += expected[i];
            }
            const SelfTestParams params{ kElementCount, kScale, 0, 0 };
            const std::vector<uint32_t> zeros(kElementCount, 0u);
            const uint64_t arrayBytes = static_cast<uint64_t>(kElementCount) * sizeof(uint32_t);

            const RhiBufferUsageFlags srvUsage = RhiBufferUsageFlags::ShaderResource | RhiBufferUsageFlags::Structured;
            const RhiBufferUsageFlags uavUsage = RhiBufferUsageFlags::UnorderedAccess | RhiBufferUsageFlags::CopySource
                | RhiBufferUsageFlags::Structured;
            BufferGuard guard(device);
            const RhiBufferHandle paramsBuffer = guard.Create(
                MakeBufferDesc(sizeof(params), sizeof(params), srvUsage, RhiMemoryUsage::GpuOnly,
                               RhiResourceState::ShaderResource), &params);
            const RhiBufferHandle inputBuffer = guard.Create(
                MakeBufferDesc(arrayBytes, sizeof(uint32_t), srvUsage, RhiMemoryUsage::GpuOnly,
                               RhiResourceState::ShaderResource), input.data());
            const RhiBufferHandle outputBuffer = guard.Create(
                MakeBufferDesc(arrayBytes, sizeof(uint32_t), uavUsage, RhiMemoryUsage::GpuOnly,
                               RhiResourceState::UnorderedAccess), zeros.data());
            const RhiBufferHandle sumBuffer = guard.Create(
                MakeBufferDesc(sizeof(uint32_t), sizeof(uint32_t), uavUsage, RhiMemoryUsage::GpuOnly,
                               RhiResourceState::UnorderedAccess), zeros.data());
            const RhiBufferHandle outputReadback = guard.Create(
                MakeBufferDesc(arrayBytes, 0, RhiBufferUsageFlags::CopyDest, RhiMemoryUsage::GpuToCpu,
                               RhiResourceState::CopyDest), nullptr);
            const RhiBufferHandle sumReadback = guard.Create(
                MakeBufferDesc(sizeof(uint32_t), 0, RhiBufferUsageFlags::CopyDest, RhiMemoryUsage::GpuToCpu,
                               RhiResourceState::CopyDest), nullptr);
            if (!paramsBuffer.IsValid() || !inputBuffer.IsValid() || !outputBuffer.IsValid() || !sumBuffer.IsValid()
                || !outputReadback.IsValid() || !sumReadback.IsValid()) {
                return "failed to create buffers";
            }

            const uint64_t cpuBase = state.descriptors.cpu.ptr;
            const uint64_t increment = state.descriptors.increment;
            const bool viewsOk =
                device.CreateRhiBufferShaderResourceView(paramsBuffer, MakeStructuredView(sizeof(params), sizeof(params)),
                                                         { cpuBase })
                && device.CreateRhiBufferShaderResourceView(inputBuffer, MakeStructuredView(arrayBytes, sizeof(uint32_t)),
                                                            { cpuBase + increment })
                && device.CreateRhiBufferUnorderedAccessView(outputBuffer, MakeStructuredView(arrayBytes, sizeof(uint32_t)),
                                                             { cpuBase + 2 * increment })
                && device.CreateRhiBufferUnorderedAccessView(sumBuffer, MakeStructuredView(sizeof(uint32_t), sizeof(uint32_t)),
                                                             { cpuBase + 3 * increment });
            if (!viewsOk) {
                return "failed to create buffer views";
            }

            std::unique_ptr<IRhiCommandEncoder> encoder = device.CreateCommandEncoder(RhiQueueType::Graphics);
            if (!encoder) {
                return "failed to create a command encoder";
            }
            encoder->BeginDebugLabel("RhiComputeSelfTest");
            encoder->SetDescriptorHeap(state.descriptors.heap);
            encoder->SetComputePipelineLayout(state.layout);
            encoder->SetComputePipeline(state.pipeline);
            for (uint32_t i = 0; i < kBindingCount; ++i) {
                encoder->SetComputeDescriptorTable(i, RhiGpuDescriptorHandle{ state.descriptors.gpu.ptr + i * increment });
            }
            RhiDispatchDesc dispatch{};
            dispatch.groupCountX = (kElementCount + 63) / 64;
            dispatch.groupCountY = 1;
            dispatch.groupCountZ = 1;
            encoder->Dispatch(dispatch);
            encoder->UavBarrier(nullptr, 0);

            const RhiResourceTransitionDesc toCopy[2] = {
                { outputBuffer, RhiResourceState::UnorderedAccess, RhiResourceState::CopySource },
                { sumBuffer, RhiResourceState::UnorderedAccess, RhiResourceState::CopySource },
            };
            encoder->TransitionResources(toCopy, 2);
            RhiBufferCopyDesc copy{};
            copy.source = outputBuffer;
            copy.destination = outputReadback;
            copy.sizeInBytes = arrayBytes;
            encoder->CopyBuffer(copy);
            copy.source = sumBuffer;
            copy.destination = sumReadback;
            copy.sizeInBytes = sizeof(uint32_t);
            encoder->CopyBuffer(copy);
            encoder->EndDebugLabel();

            if (!device.SubmitCommandEncoder(*encoder, RhiQueueType::Graphics) || !device.WaitForRhiIdle()) {
                return "submit or wait failed";
            }
            std::vector<uint32_t> output(kElementCount, 0u);
            uint32_t sum = 0;
            if (!device.ReadRhiBuffer(outputReadback, 0, output.data(), arrayBytes)
                || !device.ReadRhiBuffer(sumReadback, 0, &sum, sizeof(sum))) {
                return "readback failed";
            }

            uint32_t mismatches = 0;
            uint32_t firstBad = kElementCount;
            for (uint32_t i = 0; i < kElementCount; ++i) {
                if (output[i] != expected[i]) {
                    ++mismatches;
                    firstBad = firstBad == kElementCount ? i : firstBad;
                }
            }
            if (mismatches != 0 || sum != expectedSum) {
                std::string report = "mismatch: " + std::to_string(mismatches) + "/" + std::to_string(kElementCount)
                    + " elements, sum " + std::to_string(sum) + " (expected " + std::to_string(expectedSum) + ")";
                if (firstBad < kElementCount) {
                    report += ", first bad [" + std::to_string(firstBad) + "] " + std::to_string(output[firstBad])
                        + " (expected " + std::to_string(expected[firstBad]) + ")";
                }
                return report;
            }
            return {};
        }
    }

    std::string RunRhiComputeSelfTest(IRhiDevice& device)
    {
        static SelfTestPipeline s_pipeline;
        const std::string backend = BackendName(device.GetRhiBackendApi());
        if (s_pipeline.device != &device) {
            SelfTestPipeline created;
            std::string error;
            if (!CreatePipeline(device, created, error)) {
                return "ERR backend=" + backend + " " + error;
            }
            s_pipeline = created;
        }
        const std::string error = Run(device, s_pipeline);
        if (!error.empty()) {
            return "ERR backend=" + backend + " " + error;
        }
        return "OK backend=" + backend + " elements=" + std::to_string(kElementCount)
            + " (t0/t1/u0/u1 bound through descriptor tables, output and atomic sum match the CPU)";
    }
}
