#define NOMINMAX
#include "Renderer/Passes/Fluid/ParticleVolumeTemporal.h"

#include "Renderer/Resources/ShaderCompilationService.h"
#include "Renderer/Voxel/GpuVoxelBuffers.h"
#include "Foundation/Tools/DebugOutput.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace SasamiEngine::Render
{
    namespace
    {
        constexpr uint64_t CONSTANT_SLOT_BYTES = 256;
        constexpr uint32_t GROUP_SIZE = 8;  // numthreads(8, 8, 1) of both compute shaders

        // Root parameter indices of the compute layout (march and resolve share it).
        constexpr uint32_t ROOT_MARCH_CB = 0;     // b0 ParticleVolumeCB
        constexpr uint32_t ROOT_TEMPORAL_CB = 1;  // b1 ParticleVolumeTemporalCB
        constexpr uint32_t ROOT_CELLS = 2;        // t0 float4 grid
        constexpr uint32_t ROOT_DEPTH_TABLE = 3;  // t1 scene depth (descriptor table)
        constexpr uint32_t ROOT_UAV_FIRST = 4;    // u0 current, u1 currentDepth, u2 history read, u3 history write

        // Root parameter indices of the composite layout.
        constexpr uint32_t COMPOSITE_ROOT_CB = 0;        // b1 ParticleVolumeTemporalCB
        constexpr uint32_t COMPOSITE_ROOT_RESOLVED = 1;  // t0 resolved colour

        // Mirrors ParticleVolumeTemporalCB in the shaders.
        struct TemporalConstants
        {
            float prevViewProj[16];
            float size[4];    // w, h, 1/w, 1/h
            float params[4];  // x = blend, y = history valid
        };
        static_assert(sizeof(TemporalConstants) == 96, "TemporalConstants must match ParticleVolumeTemporalCB");

        RhiBindingRangeDesc MakeBinding(RhiBindingType type, RhiShaderStageFlags visibility, uint32_t baseRegister,
                                        bool inlineRoot, bool bufferResource)
        {
            RhiBindingRangeDesc binding{};
            binding.type = type;
            binding.visibility = visibility;
            binding.baseRegister = baseRegister;
            binding.descriptorCount = 1;
            binding.inlineRootDescriptor = inlineRoot;
            binding.bufferResource = bufferResource;
            return binding;
        }

        bool CompileShader(IRHIDevice& device, const wchar_t* path, const char* entry, bool compute,
                           std::vector<uint8_t>& outBytecode)
        {
            std::string vsTarget, psTarget;
            ShaderCompilationService::ResolveEffectiveVsPsTargets(device.GetDevice(), "6_6", vsTarget, psTarget);
            const char* profile = compute ? "cs_6_6" : psTarget.c_str();
            if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc("ParticleVolumeTemporal", path, entry,
                                                                         profile, outBytecode)
                || outBytecode.empty()) {
                DebugLog("ParticleVolumeTemporal: shader compilation failed.\n");
                return false;
            }
            return true;
        }

        RhiPipelineHandle CreateComputePipeline(IRHIDevice& device, RhiPipelineLayoutHandle layout,
                                                const wchar_t* path)
        {
            std::vector<uint8_t> bytecode;
            if (!CompileShader(device, path, "CSMain", true, bytecode)) return {};
            RhiComputePipelineDesc desc{};
            desc.layout = layout;
            desc.shader.bytecode = bytecode.data();
            desc.shader.bytecodeSize = bytecode.size();
            desc.shader.entryPoint = "CSMain";
            desc.shader.stage = RhiShaderStageFlags::Compute;
            const RhiPipelineHandle pipeline = device.CreateRhiComputePipeline(desc);
            if (!pipeline.IsValid()) {
                DebugLog("ParticleVolumeTemporal: CreateRhiComputePipeline failed.\n");
                return {};
            }
            return device.GetBindablePipelineHandle(pipeline);
        }
    }

    bool ParticleVolumeTemporal::Initialize(IRHIDevice& device)
    {
        if (m_device != nullptr) return true;
        m_device = &device;
        if (!CreatePipelines()) {
            DebugLog("ParticleVolumeTemporal::Initialize: CreatePipelines failed.\n");
            Shutdown();
            return false;
        }
        for (RhiBufferHandle& slot : m_constantRing) {
            // Constant buffers are CpuToGpu and written through UpdateRhiBuffer, as FluidHeightfieldSim.
            RhiBufferDesc desc{};
            desc.sizeInBytes = CONSTANT_SLOT_BYTES;
            desc.strideInBytes = 0;
            desc.usage = RhiBufferUsageFlags::Constant;
            desc.memoryUsage = RhiMemoryUsage::CpuToGpu;
            desc.initialState = RhiResourceState::Common;
            slot = device.CreateRhiBuffer(desc);
            if (!slot.IsValid()) {
                DebugLog("ParticleVolumeTemporal::Initialize: constant buffer creation failed.\n");
                Shutdown();
                return false;
            }
        }
        return true;
    }

    void ParticleVolumeTemporal::Shutdown()
    {
        if (m_device == nullptr) return;
        m_device->WaitForRhiIdle();
        DestroyTargets();
        for (RhiBufferHandle& slot : m_constantRing) {
            if (slot.IsValid()) m_device->DestroyRhiResource(slot);
            slot = {};
        }
        m_computeLayout = {};
        m_computeLayoutBindable = {};
        m_marchPipeline = {};
        m_resolvePipeline = {};
        m_compositeLayout = {};
        m_compositeLayoutBindable = {};
        m_compositePipeline = {};
        m_compositePipelineBindable = {};
        m_constantSlot = 0;
        m_write = 0;
        m_historyValid = false;
        m_device = nullptr;
    }

    bool ParticleVolumeTemporal::CreatePipelines()
    {
        IRHIDevice& device = *m_device;

        // Compute layout: b0 march CB, b1 temporal CB, t0 cells, t1 scene depth (table), u0..u3 images.
        RhiBindingRangeDesc computeBindings[8]{};
        computeBindings[ROOT_MARCH_CB] = MakeBinding(RhiBindingType::ConstantBuffer, RhiShaderStageFlags::Compute, 0, true, false);
        computeBindings[ROOT_TEMPORAL_CB] = MakeBinding(RhiBindingType::ConstantBuffer, RhiShaderStageFlags::Compute, 1, true, false);
        computeBindings[ROOT_CELLS] = MakeBinding(RhiBindingType::ShaderResource, RhiShaderStageFlags::Compute, 0, true, true);
        computeBindings[ROOT_DEPTH_TABLE] = MakeBinding(RhiBindingType::ShaderResource, RhiShaderStageFlags::Compute, 1, false, false);
        for (uint32_t i = 0; i < 4; ++i) {
            computeBindings[ROOT_UAV_FIRST + i] = MakeBinding(RhiBindingType::UnorderedAccess, RhiShaderStageFlags::Compute, i, true, true);
        }

        RhiStaticSamplerDesc depthSampler{};
        depthSampler.visibility = RhiShaderStageFlags::Compute;
        depthSampler.shaderRegister = 0;
        depthSampler.linearFilter = false;
        depthSampler.clamp = true;

        RhiPipelineLayoutDesc computeLayoutDesc{};
        computeLayoutDesc.bindings = computeBindings;
        computeLayoutDesc.bindingCount = static_cast<uint32_t>(std::size(computeBindings));
        computeLayoutDesc.staticSamplers = &depthSampler;
        computeLayoutDesc.staticSamplerCount = 1u;
        computeLayoutDesc.allowInputAssembler = false;
        m_computeLayout = device.CreateRhiPipelineLayout(computeLayoutDesc);
        if (!m_computeLayout.IsValid()) {
            DebugLog("ParticleVolumeTemporal: compute layout creation failed.\n");
            return false;
        }
        m_computeLayoutBindable = device.GetBindablePipelineLayoutHandle(m_computeLayout);
        m_marchPipeline = CreateComputePipeline(device, m_computeLayout, L"Fluid/ParticleVolumeMarch_CS.hlsl");
        m_resolvePipeline = CreateComputePipeline(device, m_computeLayout, L"Fluid/ParticleVolumeResolve_CS.hlsl");
        if (!m_computeLayoutBindable.IsValid() || !m_marchPipeline.IsValid() || !m_resolvePipeline.IsValid()) {
            return false;
        }

        // Composite layout: b1 temporal CB and t0 resolved colour, both pixel stage.
        RhiBindingRangeDesc compositeBindings[2]{};
        compositeBindings[COMPOSITE_ROOT_CB] = MakeBinding(RhiBindingType::ConstantBuffer, RhiShaderStageFlags::Pixel, 1, true, false);
        compositeBindings[COMPOSITE_ROOT_RESOLVED] = MakeBinding(RhiBindingType::ShaderResource, RhiShaderStageFlags::Pixel, 0, true, true);
        RhiPipelineLayoutDesc compositeLayoutDesc{};
        compositeLayoutDesc.bindings = compositeBindings;
        compositeLayoutDesc.bindingCount = static_cast<uint32_t>(std::size(compositeBindings));
        compositeLayoutDesc.allowInputAssembler = true;
        m_compositeLayout = device.CreateRhiPipelineLayout(compositeLayoutDesc);
        if (!m_compositeLayout.IsValid()) {
            DebugLog("ParticleVolumeTemporal: composite layout creation failed.\n");
            return false;
        }

        std::vector<uint8_t> vsBytecode;
        std::vector<uint8_t> psBytecode;
        std::string vsTarget, psTarget;
        ShaderCompilationService::ResolveEffectiveVsPsTargets(device.GetDevice(), "6_6", vsTarget, psTarget);
        if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc("ParticleVolumeTemporal", L"Fluid/SmokeVolume_VS.hlsl", "VSMain", vsTarget.c_str(), vsBytecode)
            || !ShaderCompilationService::GetOrCompileShaderBytecodeDxc("ParticleVolumeTemporal", L"Fluid/ParticleVolumeComposite_PS.hlsl", "PSMain", psTarget.c_str(), psBytecode)) {
            DebugLog("ParticleVolumeTemporal: composite shader compilation failed.\n");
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

        const RhiFormat colorFormat = RhiFormat::R16G16B16A16Float;  // SceneColor is HDR
        RhiGraphicsPipelineDesc pipelineDesc{};
        pipelineDesc.layout = m_compositeLayout;
        pipelineDesc.shaders = shaders;
        pipelineDesc.shaderCount = static_cast<uint32_t>(std::size(shaders));
        pipelineDesc.vertexBindingCount = 0;
        pipelineDesc.vertexAttributeCount = 0;
        pipelineDesc.topology = RhiPrimitiveTopology::TriangleList;
        pipelineDesc.raster.cullMode = RhiCullMode::None;
        pipelineDesc.depthStencil.depthTestEnabled = false;
        pipelineDesc.depthStencil.depthWriteEnabled = false;
        pipelineDesc.depthStencil.stencilEnabled = false;
        pipelineDesc.blend.alphaBlendEnabled = true;  // ONE / INV_SRC_ALPHA, the resolved colour is premultiplied
        pipelineDesc.blend.premultipliedAlpha = true;
        pipelineDesc.colorFormats = &colorFormat;
        pipelineDesc.colorFormatCount = 1;
        pipelineDesc.depthStencilFormat = RhiFormat::Unknown;
        m_compositePipeline = device.CreateRhiGraphicsPipeline(pipelineDesc);
        if (!m_compositePipeline.IsValid()) {
            DebugLog("ParticleVolumeTemporal: CreateRhiGraphicsPipeline failed.\n");
            return false;
        }
        m_compositeLayoutBindable = device.GetBindablePipelineLayoutHandle(m_compositeLayout);
        m_compositePipelineBindable = device.GetBindablePipelineHandle(m_compositePipeline);
        if (!m_compositeLayoutBindable.IsValid() || !m_compositePipelineBindable.IsValid()) {
            DebugLog("ParticleVolumeTemporal: failed to resolve bindable composite handles.\n");
            return false;
        }
        return true;
    }

    void ParticleVolumeTemporal::DestroyTargets()
    {
        if (m_current.IsValid()) m_device->DestroyRhiResource(m_current);
        if (m_currentDepth.IsValid()) m_device->DestroyRhiResource(m_currentDepth);
        m_current = {};
        m_currentDepth = {};
        for (int i = 0; i < 2; ++i) {
            if (m_history[i].IsValid()) m_device->DestroyRhiResource(m_history[i]);
            m_history[i] = {};
            m_historyReadable[i] = false;
        }
        m_width = 0;
        m_height = 0;
    }

    bool ParticleVolumeTemporal::EnsureTargets(uint32_t width, uint32_t height)
    {
        if (width == 0 || height == 0) return false;
        if (width == m_width && height == m_height && m_current.IsValid()) return true;

        // The previous frames may still read the old images.
        m_device->WaitForRhiIdle();
        DestroyTargets();

        const uint64_t pixels = uint64_t(width) * height;
        const RhiBufferUsageFlags usage = RhiBufferUsageFlags::ShaderResource | RhiBufferUsageFlags::UnorderedAccess
                                          | RhiBufferUsageFlags::Structured;
        auto create = [&](uint64_t stride) {
            return m_device->CreateRhiBuffer(
                Voxel::GpuVoxelBuffers::MakeBufferDesc(pixels * stride, static_cast<uint32_t>(stride), usage,
                                                       RhiMemoryUsage::GpuOnly, RhiResourceState::UnorderedAccess),
                nullptr);
        };
        m_current = create(8);
        m_currentDepth = create(4);
        m_history[0] = create(8);
        m_history[1] = create(8);
        if (!m_current.IsValid() || !m_currentDepth.IsValid() || !m_history[0].IsValid() || !m_history[1].IsValid()) {
            DebugLog("ParticleVolumeTemporal: image buffer creation failed.\n");
            DestroyTargets();
            return false;
        }
        m_width = width;
        m_height = height;
        m_write = 0;
        ResetHistory();
        return true;
    }

    bool ParticleVolumeTemporal::Record(IRhiCommandEncoder& enc, const RenderPassFrameInputs& inputs,
                                        RhiGpuAddress marchCbGpu, RhiGpuAddress cellsGpu, float blend)
    {
        if (m_device == nullptr || inputs.execution.viewport == nullptr) return false;
        if (inputs.camera.pv == nullptr) return false;
        if (marchCbGpu == 0 || cellsGpu == 0) return false;

        const uint32_t width = static_cast<uint32_t>(std::lround(inputs.execution.viewport->Width));
        const uint32_t height = static_cast<uint32_t>(std::lround(inputs.execution.viewport->Height));
        if (!EnsureTargets(width, height)) return false;
        if (inputs.gbuffer.depthSrv.ptr == 0) return true;  // the march needs the scene depth

        const float* pv = inputs.camera.pv;
        const float* camPos = inputs.camera.pos;
        if (m_historyValid && camPos != nullptr) {
            const float dx = camPos[0] - m_prevCamPos[0];
            const float dy = camPos[1] - m_prevCamPos[1];
            const float dz = camPos[2] - m_prevCamPos[2];
            if (dx * dx + dy * dy + dz * dz > TELEPORT_DISTANCE * TELEPORT_DISTANCE) {
                m_historyValid = false;  // camera cut: the reprojection would smear
            }
        }

        TemporalConstants constants{};
        std::memcpy(constants.prevViewProj, m_historyValid ? m_prevViewProj : pv, sizeof(constants.prevViewProj));
        constants.size[0] = static_cast<float>(width);
        constants.size[1] = static_cast<float>(height);
        constants.size[2] = 1.0f / static_cast<float>(width);
        constants.size[3] = 1.0f / static_cast<float>(height);
        constants.params[0] = std::clamp(blend, 0.01f, 1.0f);
        constants.params[1] = m_historyValid ? 1.0f : 0.0f;

        const RhiBufferHandle constantBuffer = m_constantRing[m_constantSlot];
        if (!m_device->UpdateRhiBuffer(constantBuffer, 0, &constants, sizeof(constants))) {
            DebugLog("ParticleVolumeTemporal::Record: constant update failed.\n");
            return false;
        }
        const RhiGpuAddress temporalCbGpu = m_device->GetRhiBufferGpuAddress(constantBuffer);
        const uint32_t write = m_write;
        const uint32_t read = write ^ 1u;
        const RhiGpuAddress historyReadGpu = m_device->GetRhiBufferGpuAddress(m_history[read]);
        const RhiGpuAddress historyWriteGpu = m_device->GetRhiBufferGpuAddress(m_history[write]);
        const RhiGpuAddress currentGpu = m_device->GetRhiBufferGpuAddress(m_current);
        const RhiGpuAddress currentDepthGpu = m_device->GetRhiBufferGpuAddress(m_currentDepth);
        if (temporalCbGpu == 0 || historyReadGpu == 0 || historyWriteGpu == 0 || currentGpu == 0 || currentDepthGpu == 0) {
            return false;
        }

        // Both histories go back to UnorderedAccess for the compute passes (the read one was last sampled by the
        // composite, the write one two frames ago).
        for (const uint32_t index : { read, write }) {
            if (!m_historyReadable[index]) continue;
            RhiResourceTransitionDesc toUav{};
            toUav.resource = m_history[index];
            toUav.before = RhiResourceState::ShaderResource;
            toUav.after = RhiResourceState::UnorderedAccess;
            enc.TransitionResources(&toUav, 1);
            m_historyReadable[index] = false;
        }

        RhiDispatchDesc dispatch{};
        dispatch.groupCountX = (width + GROUP_SIZE - 1) / GROUP_SIZE;
        dispatch.groupCountY = (height + GROUP_SIZE - 1) / GROUP_SIZE;
        dispatch.groupCountZ = 1;

        auto bindCompute = [&](RhiPipelineHandle pipeline) {
            enc.SetComputePipelineLayout(m_computeLayoutBindable);
            enc.SetComputePipeline(pipeline);
            enc.SetComputeConstantBufferView(ROOT_MARCH_CB, marchCbGpu);
            enc.SetComputeConstantBufferView(ROOT_TEMPORAL_CB, temporalCbGpu);
            enc.SetComputeShaderResourceView(ROOT_CELLS, cellsGpu);
            enc.SetComputeDescriptorTable(ROOT_DEPTH_TABLE, { inputs.gbuffer.depthSrv.ptr });
            enc.SetComputeUnorderedAccessView(ROOT_UAV_FIRST + 0, currentGpu);
            enc.SetComputeUnorderedAccessView(ROOT_UAV_FIRST + 1, currentDepthGpu);
            enc.SetComputeUnorderedAccessView(ROOT_UAV_FIRST + 2, historyReadGpu);
            enc.SetComputeUnorderedAccessView(ROOT_UAV_FIRST + 3, historyWriteGpu);
        };

        bindCompute(m_marchPipeline);
        enc.Dispatch(dispatch);
        enc.UavBarrier(nullptr, 0);  // the resolve reads the whole current image

        bindCompute(m_resolvePipeline);
        enc.Dispatch(dispatch);

        RhiResourceTransitionDesc toSrv{};
        toSrv.resource = m_history[write];
        toSrv.before = RhiResourceState::UnorderedAccess;
        toSrv.after = RhiResourceState::ShaderResource;
        enc.TransitionResources(&toSrv, 1);
        m_historyReadable[write] = true;

        enc.SetGraphicsPipelineLayout(m_compositeLayoutBindable);
        enc.SetGraphicsPipeline(m_compositePipelineBindable);
        enc.SetViewports(reinterpret_cast<const RhiViewport*>(inputs.execution.viewport), 1);
        enc.SetScissors(reinterpret_cast<const RhiRect*>(inputs.execution.scissorRect), 1);
        enc.SetPrimitiveTopology(RhiPrimitiveTopology::TriangleList);
        enc.SetGraphicsConstantBufferView(COMPOSITE_ROOT_CB, temporalCbGpu);
        enc.SetGraphicsShaderResourceView(COMPOSITE_ROOT_RESOLVED, historyWriteGpu);
        enc.Draw({ 3u, 1u, 0u, 0u });

        std::memcpy(m_prevViewProj, pv, sizeof(m_prevViewProj));
        if (camPos != nullptr) {
            std::memcpy(m_prevCamPos, camPos, sizeof(m_prevCamPos));
        }
        m_historyValid = true;
        m_write ^= 1u;
        m_constantSlot = (m_constantSlot + 1) % RING_SIZE;
        return true;
    }

} // namespace SasamiEngine::Render
