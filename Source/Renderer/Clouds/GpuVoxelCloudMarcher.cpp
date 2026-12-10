#include "Renderer/Clouds/GpuVoxelCloudMarcher.h"

#include "Renderer/Resources/ShaderCompilationService.h"
#include "Renderer/RHI/RhiBufferHelpers.h"

#include <cstring>
#include <iterator>
#include <memory>

namespace SasamiEngine::inline Renderer::Clouds
{
    namespace
    {
        using namespace RHI::RhiBufferHelpers;

        constexpr uint32_t kGroupSize = 8;
        constexpr uint32_t kConstantBytes = 256;   // CBV size alignment
        constexpr uint32_t kSlotConstants = 0;     // b0, inline
        constexpr uint32_t kSlotTextures = 1;      // t0..t6, table
        constexpr uint32_t kSlotOutput = 2;        // u0, inline
        static_assert(sizeof(VoxelCloudGpuConstants) <= kConstantBytes, "constants must fit one CBV");
    }

    bool GpuVoxelCloudMarcher::Initialize(IRhiDevice& device, std::string& outError)
    {
        if (m_device != nullptr) {
            return true;
        }
        if (device.GetRhiBackendApi() != RhiBackendApi::DirectX12) {
            outError = "GpuVoxelCloudMarcher: only the D3D12 backend is supported";
            return false;
        }
        std::vector<uint8_t> bytecode;
        if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc(
                "VoxelCloud", L"Effects/Volumetric/Cloud/VoxelCloudImage_CS.hlsl", "CSMain", "cs_6_0", bytecode)
            || bytecode.empty()) {
            outError = "GpuVoxelCloudMarcher: failed to compile VoxelCloudImage_CS.hlsl";
            return false;
        }
        RhiShaderModuleDesc shaderDesc{};
        shaderDesc.bytecode = bytecode.data();
        shaderDesc.bytecodeSize = bytecode.size();
        shaderDesc.entryPoint = "CSMain";
        shaderDesc.stage = RhiShaderStageFlags::Compute;

        RhiBindingRangeDesc bindings[3]{};
        for (RhiBindingRangeDesc& binding : bindings) {
            binding.visibility = RhiShaderStageFlags::Compute;
        }
        bindings[kSlotConstants].type = RhiBindingType::ConstantBuffer;
        bindings[kSlotConstants].inlineRootDescriptor = true;
        bindings[kSlotConstants].bufferResource = true;
        bindings[kSlotTextures].type = RhiBindingType::ShaderResource;
        bindings[kSlotTextures].descriptorCount = VoxelCloudGpuVolume::TEXTURE_COUNT;
        bindings[kSlotOutput].type = RhiBindingType::UnorderedAccess;
        bindings[kSlotOutput].inlineRootDescriptor = true;
        bindings[kSlotOutput].bufferResource = true;

        RhiStaticSamplerDesc samplers[2]{};
        for (uint32_t i = 0; i < 2; ++i) {
            samplers[i].visibility = RhiShaderStageFlags::Compute;
            samplers[i].shaderRegister = i;
            samplers[i].linearFilter = true;
            samplers[i].clamp = i == 0;   // s0 fields clamp, s1 noise wrap
        }

        RhiPipelineLayoutDesc layoutDesc{};
        layoutDesc.bindings = bindings;
        layoutDesc.bindingCount = static_cast<uint32_t>(std::size(bindings));
        layoutDesc.staticSamplers = samplers;
        layoutDesc.staticSamplerCount = static_cast<uint32_t>(std::size(samplers));
        layoutDesc.allowInputAssembler = false;
        const RhiPipelineLayoutHandle layout = device.CreateRhiPipelineLayout(layoutDesc);
        if (!layout.IsValid()) {
            outError = "GpuVoxelCloudMarcher: failed to create the pipeline layout";
            return false;
        }
        RhiComputePipelineDesc pipelineDesc{};
        pipelineDesc.layout = layout;
        pipelineDesc.shader = shaderDesc;
        const RhiPipelineHandle pipeline = device.CreateRhiComputePipeline(pipelineDesc);
        if (!pipeline.IsValid()) {
            outError = "GpuVoxelCloudMarcher: failed to create the compute pipeline";
            return false;
        }
        m_bindableLayout = device.GetBindablePipelineLayoutHandle(layout);
        m_bindablePipeline = device.GetBindablePipelineHandle(pipeline);
        if (!m_bindableLayout.IsValid() || !m_bindablePipeline.IsValid()) {
            outError = "GpuVoxelCloudMarcher: failed to resolve bindable pipeline handles";
            return false;
        }
        m_descriptors =
            device.AllocateRhiDescriptors(RhiDescriptorHeapType::CbvSrvUav, VoxelCloudGpuVolume::TEXTURE_COUNT, true);
        if (!m_descriptors.IsValid() || m_descriptors.heap.id == 0) {
            outError = "GpuVoxelCloudMarcher: failed to allocate shader-visible descriptors";
            return false;
        }
        m_device = &device;
        return true;
    }

    bool GpuVoxelCloudMarcher::March(const VoxelCloudGpuVolume& volume, const VoxelCloudRenderSettings& settings,
                                     const Voxel::SdfTraceCamera& camera, uint32_t width, uint32_t height,
                                     std::vector<float>& outRadianceTransmittance, std::string& outError)
    {
        if (m_device == nullptr) {
            outError = "GpuVoxelCloudMarcher: not initialized";
            return false;
        }
        if (!volume.HasData() || width == 0 || height == 0) {
            outError = "GpuVoxelCloudMarcher: no uploaded cloud or empty image";
            return false;
        }

        VoxelCloudGpuConstants constants =
            BuildVoxelCloudGpuConstants(settings, volume.Desc(), volume.NoFeatureDistance(), camera.position);
        for (int i = 0; i < 3; ++i) {
            constants.ray[0 + i] = camera.right[i] * camera.tanHalfFovX;
            constants.ray[4 + i] = camera.up[i] * camera.tanHalfFovY;
            constants.ray[8 + i] = camera.forward[i];
        }
        constants.ray[12] = static_cast<float>(width);
        constants.ray[13] = static_cast<float>(height);
        uint8_t constantBytes[kConstantBytes]{};
        std::memcpy(constantBytes, &constants, sizeof(constants));

        const uint64_t pixelCount = static_cast<uint64_t>(width) * height;
        const uint64_t outputBytes = pixelCount * sizeof(float) * 4;
        BufferGuard guard(*m_device);
        const RhiBufferHandle constantBuffer = guard.Create(
            MakeBufferDesc(kConstantBytes, 0, RhiBufferUsageFlags::Constant, RhiMemoryUsage::CpuToGpu,
                           RhiResourceState::ShaderResource),
            nullptr);
        const RhiBufferHandle outputBuffer = guard.Create(
            MakeBufferDesc(outputBytes, sizeof(float) * 4,
                           RhiBufferUsageFlags::UnorderedAccess | RhiBufferUsageFlags::CopySource
                               | RhiBufferUsageFlags::Structured,
                           RhiMemoryUsage::GpuOnly, RhiResourceState::UnorderedAccess),
            nullptr);
        const RhiBufferHandle readbackBuffer = guard.Create(
            MakeBufferDesc(outputBytes, 0, RhiBufferUsageFlags::CopyDest, RhiMemoryUsage::GpuToCpu,
                           RhiResourceState::CopyDest),
            nullptr);
        if (!constantBuffer.IsValid() || !outputBuffer.IsValid() || !readbackBuffer.IsValid()
            || !m_device->UpdateRhiBuffer(constantBuffer, 0, constantBytes, kConstantBytes)) {
            outError = "GpuVoxelCloudMarcher: failed to create GPU buffers";
            return false;
        }
        if (!volume.WriteViews(m_descriptors.cpu, m_descriptors.increment)) {
            outError = "GpuVoxelCloudMarcher: failed to create views";
            return false;
        }

        std::unique_ptr<IRhiCommandEncoder> encoder = m_device->CreateCommandEncoder(RhiQueueType::Graphics);
        if (!encoder) {
            outError = "GpuVoxelCloudMarcher: failed to create a command encoder";
            return false;
        }
        encoder->BeginDebugLabel("VoxelCloud.ImageMarch");
        encoder->SetDescriptorHeap(m_descriptors.heap);
        encoder->SetComputePipelineLayout(m_bindableLayout);
        encoder->SetComputePipeline(m_bindablePipeline);
        encoder->SetComputeConstantBufferView(kSlotConstants, m_device->GetRhiBufferGpuAddress(constantBuffer));
        encoder->SetComputeDescriptorTable(kSlotTextures, m_descriptors.gpu);
        encoder->SetComputeUnorderedAccessView(kSlotOutput, m_device->GetRhiBufferGpuAddress(outputBuffer));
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

        if (!m_device->SubmitCommandEncoder(*encoder, RhiQueueType::Graphics)) {
            outError = "GpuVoxelCloudMarcher: failed to submit the command encoder";
            return false;
        }
        if (!m_device->WaitForRhiIdle()) {
            outError = "GpuVoxelCloudMarcher: waiting for the GPU failed";
            return false;
        }
        outRadianceTransmittance.resize(static_cast<size_t>(pixelCount) * 4);
        if (!m_device->ReadRhiBuffer(readbackBuffer, 0, outRadianceTransmittance.data(), outputBytes)) {
            outError = "GpuVoxelCloudMarcher: failed to read back the pixels";
            return false;
        }
        return true;
    }
}
