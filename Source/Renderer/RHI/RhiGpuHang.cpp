#include "Renderer/RHI/RhiGpuHang.h"

#include "Renderer/RHI/RhiBufferHelpers.h"
#include "Renderer/RHI/RhiComputeShaderSource.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

import Sasami.Common;

namespace SasamiEngine::inline Renderer::RHI
{
    std::string SubmitRhiGpuHang(IRhiDevice& device)
    {
        using namespace RhiBufferHelpers;

        // The pipeline, buffer, descriptors and encoder are never released: the GPU is still running the kernel
        // when this returns, and the device is removed before it could finish. A second call would replace the
        // encoder the GPU still reads, so it is refused.
        static std::unique_ptr<IRhiCommandEncoder> s_encoder;
        if (s_encoder) {
            return "ERR gpu.hang was already submitted in this run";
        }
        if (device.GetRhiBackendApi() != RhiBackendApi::DirectX12) {
            return "ERR gpu.hang is DX12 only (DirectX Dump Files are a D3D12 feature)";
        }
        std::vector<uint8_t> code;
        std::string error;
        if (!LoadRhiComputeShader(device.GetRhiBackendApi(), L"Debug/GpuHang_CS.hlsl", "CSMain", code, error)) {
            return "ERR " + error;
        }
        RhiShaderModuleDesc shader{};
        shader.bytecode = code.data();
        shader.bytecodeSize = code.size();
        shader.entryPoint = "CSMain";
        shader.stage = RhiShaderStageFlags::Compute;

        RhiBindingRangeDesc binding{};
        binding.type = RhiBindingType::UnorderedAccess;
        binding.visibility = RhiShaderStageFlags::Compute;
        binding.baseRegister = 0;
        binding.descriptorCount = 1;
        binding.bufferResource = true;
        RhiPipelineLayoutDesc layoutDesc{};
        layoutDesc.bindings = &binding;
        layoutDesc.bindingCount = 1;
        layoutDesc.allowInputAssembler = false;
        const RhiPipelineLayoutHandle layout = device.CreateRhiPipelineLayout(layoutDesc);
        RhiComputePipelineDesc pipelineDesc{};
        pipelineDesc.layout = layout;
        pipelineDesc.shader = shader;
        const RhiPipelineHandle pipeline = layout.IsValid() ? device.CreateRhiComputePipeline(pipelineDesc) : RhiPipelineHandle{};
        const RhiDescriptorAllocation descriptors = device.AllocateRhiDescriptors(RhiDescriptorHeapType::CbvSrvUav, 1, true);
        if (!pipeline.IsValid() || !descriptors.IsValid()) {
            return "ERR failed to create the pipeline or allocate a descriptor";
        }

        const uint32_t zero = 0;
        const RhiBufferHandle counter = device.CreateRhiBuffer(
            MakeBufferDesc(sizeof(zero), sizeof(zero), RhiBufferUsageFlags::UnorderedAccess | RhiBufferUsageFlags::Structured,
                           RhiMemoryUsage::GpuOnly, RhiResourceState::UnorderedAccess), &zero);
        if (!counter.IsValid()
            || !device.CreateRhiBufferUnorderedAccessView(counter, MakeStructuredView(sizeof(zero), sizeof(zero)),
                                                          { descriptors.cpu.ptr })) {
            return "ERR failed to create the counter buffer";
        }

        s_encoder = device.CreateCommandEncoder(RhiQueueType::Graphics);
        if (!s_encoder) {
            return "ERR failed to create a command encoder";
        }
        s_encoder->BeginDebugLabel("GpuHang");
        s_encoder->SetDescriptorHeap(descriptors.heap);
        s_encoder->SetComputePipelineLayout(device.GetBindablePipelineLayoutHandle(layout));
        s_encoder->SetComputePipeline(device.GetBindablePipelineHandle(pipeline));
        s_encoder->SetComputeDescriptorTable(0, RhiGpuDescriptorHandle{ descriptors.gpu.ptr });
        RhiDispatchDesc dispatch{};
        dispatch.groupCountX = 1;
        dispatch.groupCountY = 1;
        dispatch.groupCountZ = 1;
        s_encoder->Dispatch(dispatch);
        s_encoder->EndDebugLabel();
        if (!device.SubmitCommandEncoder(*s_encoder, RhiQueueType::Graphics)) {
            s_encoder.reset(); // nothing reached the GPU, so a retry in this run is safe
            return "ERR submit failed";
        }
        DebugLog("[GpuHang] submitted a kernel that never finishes in time; expect a TDR and [DumpFile] lines.\n");
        return "OK submitted (expect device removal within a few seconds; see the [DumpFile] lines in exe.log)";
    }
}
