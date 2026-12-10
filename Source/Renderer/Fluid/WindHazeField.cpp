#define NOMINMAX
#include "Renderer/Fluid/WindHazeField.h"

import Sasami.Common;
#include "Renderer/Resources/ShaderCompilationService.h"
#include "Renderer/Resources/SrvDescriptorAllocator.h"
#include "Renderer/Utilities/ResourceUploadUtility.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "d3dx12.h"

namespace SasamiEngine::inline Renderer
{
    namespace
    {
        constexpr D3D12_RESOURCE_STATES kReadState = static_cast<D3D12_RESOURCE_STATES>(
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        constexpr const char* kKernelEntry = "CS_Advect";
    }

    WindHazeField::~WindHazeField()
    {
        if (m_cbMapped && m_cb.IsValid()) {
            m_cb.Unmap(0, nullptr);
        }
        m_cbMapped = nullptr;
    }

    void WindHazeField::SetSettings(const Renderer::Settings::WindHazeSettings& settings)
    {
        const float oldCell = m_settings.cell;
        m_settings = settings;
        m_settings.density = (std::max)(settings.density, 0.0f);
        m_settings.rate = (std::max)(settings.rate, 0.0f);
        m_settings.tau = (std::max)(settings.tau, 0.05f);
        m_settings.noise = std::clamp(settings.noise, 0.0f, 1.0f);
        m_settings.height = (std::max)(settings.height, 0.1f);
        m_settings.cell = std::clamp(settings.cell, 0.25f, 64.0f);
        // At least four times the edge fade of WindHazeExtinction (8 cells in xz, 2 in y), so the fades do not
        // overlap and thin the whole window.
        m_settings.res = std::clamp(settings.res, 32u, 256u);
        m_settings.layers = std::clamp(settings.layers, 8u, 128u);
        if (!m_settings.enabled || m_settings.cell != oldCell) {
            // Start from the steady state the next time it steps.
            m_steps = 0u;
            m_needsReset = true;
        }
    }

    Renderer::Settings::WindHazeStats WindHazeField::GetStats() const
    {
        Renderer::Settings::WindHazeStats stats;
        stats.countX = m_count[0];
        stats.countY = m_count[1];
        stats.countZ = m_count[2];
        stats.cellSize = m_settings.cell;
        for (int i = 0; i < 3; ++i) {
            stats.origin[i] = m_origin[i];
        }
        stats.steps = m_steps;
        return stats;
    }

    void WindHazeField::SetWind(const DynamicWindSources& winds, const float ambientWind[3])
    {
        m_simCB.windCount[0] = winds.PackGpu(m_simCB.sources);
        for (int i = 0; i < 3; ++i) {
            m_simCB.ambientWind[i] = ambientWind[i];
        }
    }

    void WindHazeField::SetVoxelWindField(const VoxelWindFieldBinding& binding)
    {
        m_voxelWind = binding;
        m_simCB.voxelWind = PackVoxelWindGrid(binding);
    }

    bool WindHazeField::CreatePipeline(IRHIDevice& device)
    {
        ID3D12Device* dev = device.GetDevice();
        if (device.GetRhiBackendApi() != RhiBackendApi::DirectX12 || !dev) {
            m_lastError = "DX12 only";
            return false;
        }
        // [0] b0 SimCB, [1] t0 state read, [2] u0 state write, [3..6] t1-t4 voxel wind SDF / u / v / w.
        // All root descriptors, built through IRhiDevice as WaterFogSheet's.
        auto rootDescriptor = [](RhiBindingType type, uint32_t reg) {
            RhiBindingRangeDesc b{};
            b.type = type;
            b.baseRegister = reg;
            b.inlineRootDescriptor = true;
            b.bufferResource = true;
            return b;
        };
        RhiBindingRangeDesc bindings[7] = {
            rootDescriptor(RhiBindingType::ConstantBuffer, 0),
            rootDescriptor(RhiBindingType::ShaderResource, 0),
            rootDescriptor(RhiBindingType::UnorderedAccess, 0),
        };
        for (uint32_t i = 0; i < 4; ++i) {
            bindings[3 + i] = rootDescriptor(RhiBindingType::ShaderResource, 1 + i);
        }
        RhiPipelineLayoutDesc layoutDesc{};
        layoutDesc.bindings = bindings;
        layoutDesc.bindingCount = 7;
        layoutDesc.allowInputAssembler = false;
        const RhiPipelineLayoutHandle layout = device.CreateRhiPipelineLayout(layoutDesc);
        const RhiPipelineLayoutHandle bindableLayout =
            layout.IsValid() ? device.GetBindablePipelineLayoutHandle(layout) : RhiPipelineLayoutHandle{};
        if (!bindableLayout.IsValid()) {
            m_lastError = "CreateRhiPipelineLayout failed";
            return false;
        }
        m_rootSig = reinterpret_cast<ID3D12RootSignature*>(static_cast<uintptr_t>(bindableLayout.id));

        const std::string profile = "cs_" + ShaderCompilationService::ResolveEffectiveShaderModel(dev, "6_6");
        std::vector<uint8_t> bytecode;
        if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc(
                "Fluid", L"Compute/Fluid/WindHaze_CS.hlsl", kKernelEntry, profile.c_str(), bytecode)) {
            m_lastError = "shader compile failed: WindHaze_CS.hlsl";
            return false;
        }
        RhiComputePipelineDesc desc{};
        desc.layout = layout;
        desc.shader.bytecode = bytecode.data();
        desc.shader.bytecodeSize = bytecode.size();
        desc.shader.entryPoint = kKernelEntry;
        desc.shader.stage = RhiShaderStageFlags::Compute;
        const RhiPipelineHandle pipeline = device.CreateRhiComputePipeline(desc);
        const RhiPipelineHandle bindable =
            pipeline.IsValid() ? device.GetBindablePipelineHandle(pipeline) : RhiPipelineHandle{};
        if (!bindable.IsValid()) {
            m_lastError = "CreateRhiComputePipeline failed";
            return false;
        }
        m_pso = reinterpret_cast<ID3D12PipelineState*>(static_cast<uintptr_t>(bindable.id));
        return true;
    }

    bool WindHazeField::AllocateBuffers(IRHIDevice& device, uint32_t countX, uint32_t countY, uint32_t countZ)
    {
        if (m_state[0].IsValid()) {
            device.WaitForGPU();   // a previous frame may still read or write the old buffers
        }
        const UINT elements = HEADER_FLOATS + countX * countY * countZ;
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width = static_cast<UINT64>(elements) * sizeof(float);
        desc.Height = desc.DepthOrArraySize = desc.MipLevels = 1;
        desc.SampleDesc.Count = 1;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = DXGI_FORMAT_UNKNOWN;
        srv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Buffer.NumElements = elements;
        srv.Buffer.StructureByteStride = sizeof(float);
        for (int i = 0; i < 2; ++i) {
            m_state[i].Reset();
            if (FAILED(device.CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, kReadState, nullptr, m_state[i]))) {
                m_lastError = "buffer allocation failed";
                // Drop both and stop stepping, so IsActive() is false and the fog never binds a freed buffer.
                m_state[0].Reset();
                m_state[1].Reset();
                m_steps = 0u;
                m_count[0] = m_count[1] = m_count[2] = 0u;
                return false;
            }
            device.GetDevice()->CreateShaderResourceView(m_state[i].Get(), &srv, m_srvCpu[i]);
        }
        m_count[0] = countX;
        m_count[1] = countY;
        m_count[2] = countZ;
        m_readIndex = 0;
        m_steps = 0u;
        m_lastError.clear();   // a retry after a failed allocation succeeded
        m_needsReset = true;   // raw default heap: contents undefined until the reset step
        DebugLog(("WindHazeField: allocated " + std::to_string(countX) + "x" + std::to_string(countY) + "x"
                  + std::to_string(countZ) + " cells\n").c_str());
        return true;
    }

    bool WindHazeField::PrepareFrame(IRHIDevice& device, SrvDescriptorAllocator& allocator)
    {
        if (!m_settings.enabled) {
            return true;
        }
        if (!m_pipelineTried) {
            m_pipelineTried = true;
            bool ok = CreatePipeline(device);
            if (ok && !ResourceUploadUtility::CreateUploadBuffer(device, sizeof(SimCBData), m_cb,
                                                                 reinterpret_cast<void**>(&m_cbMapped))) {
                m_lastError = "constant buffer allocation failed";
                ok = false;
            }
            CpuDescriptorHandle cpu{};
            GpuDescriptorHandle gpu{};
            if (ok && !allocator.Allocate(2, cpu, gpu)) {
                m_lastError = "descriptor allocation failed";
                ok = false;
            }
            if (!ok) {
                DebugLog(("WindHazeField: " + m_lastError + "\n").c_str());
                m_pso = nullptr;
                return false;
            }
            const UINT increment = device.GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            for (int i = 0; i < 2; ++i) {
                m_srvCpu[i] = cpu;
                m_srvCpu[i].ptr += static_cast<SIZE_T>(increment) * i;
                m_srvGpu[i] = gpu;
                m_srvGpu[i].ptr += static_cast<UINT64>(increment) * i;
            }
            std::memset(m_cbMapped, 0, sizeof(SimCBData));
            DebugLog("WindHazeField: pipeline created\n");
        }
        if (!m_pso || !m_cbMapped) {
            return false;
        }
        if (m_count[0] != m_settings.res || m_count[1] != m_settings.layers || m_count[2] != m_settings.res
            || !m_state[0].IsValid()) {
            return AllocateBuffers(device, m_settings.res, m_settings.layers, m_settings.res);
        }
        return true;
    }

    bool WindHazeField::Update(float dt, CommandList& cmdList, const float cameraPos[3])
    {
        if (!m_settings.enabled || !m_pso || !m_cbMapped || m_count[0] == 0u || !m_state[0].IsValid()) {
            return true;
        }
        ID3D12GraphicsCommandList* cl = cmdList.Get();
        if (!cl) {
            return false;
        }
        dt = std::clamp(dt, 0.0f, 0.1f);
        m_time = std::fmod(m_time + dt, 3600.0f);

        // Window centred on the camera, snapped to whole cells so a still camera keeps the same cells.
        const float cell = m_settings.cell;
        for (int i = 0; i < 3; ++i) {
            m_simCB.prevOrigin[i] = m_origin[i];
            m_origin[i] = (std::floor(cameraPos[i] / cell) - static_cast<float>(m_count[i] / 2u)) * cell;
            m_simCB.origin[i] = m_origin[i];
            m_simCB.count[i] = m_count[i];
        }
        m_simCB.origin[3] = cell;
        m_simCB.prevOrigin[3] = 1.0f / cell;
        m_simCB.count[3] = m_needsReset ? 1u : 0u;
        m_simCB.params[0] = dt;
        m_simCB.params[1] = std::exp(-dt / m_settings.tau);
        m_simCB.params[2] = m_settings.rate;
        m_simCB.params[3] = m_settings.noise;
        m_simCB.shape[0] = m_time;
        m_simCB.shape[1] = 1.0f / m_settings.height;
        m_simCB.shape[2] = m_settings.base;
        m_simCB.shape[3] = m_settings.tau;
        m_simCB.ambientWind[3] = m_settings.density;
        std::memcpy(m_cbMapped, &m_simCB, sizeof(m_simCB));
        m_needsReset = false;

        const int writeIndex = 1 - m_readIndex;
        Resource& readState = m_state[m_readIndex];
        Resource& writeState = m_state[writeIndex];

        const D3D12_RESOURCE_BARRIER toWrite = CD3DX12_RESOURCE_BARRIER::Transition(
            writeState.Get(), kReadState, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        cl->ResourceBarrier(1, &toWrite);

        cl->SetComputeRootSignature(m_rootSig);
        cl->SetComputeRootConstantBufferView(0, m_cb.GetGPUVirtualAddress());
        cl->SetComputeRootShaderResourceView(1, readState.GetGPUVirtualAddress());
        cl->SetComputeRootUnorderedAccessView(2, writeState.GetGPUVirtualAddress());
        const bool voxelWindOn = m_simCB.voxelWind.dims[3] != 0u && m_voxelWind.IsValid();
        for (UINT i = 0; i < 4; ++i) {
            const D3D12_GPU_VIRTUAL_ADDRESS va = voxelWindOn
                ? static_cast<D3D12_GPU_VIRTUAL_ADDRESS>(m_voxelWind.buffers[i])
                : readState.GetGPUVirtualAddress();
            cl->SetComputeRootShaderResourceView(3 + i, va);
        }
        cl->SetPipelineState(m_pso);
#if defined(_DEBUG)
        DebugIncrementDispatchCount();
#endif
        cl->Dispatch((m_count[0] + 3u) / 4u, (m_count[1] + 3u) / 4u, (m_count[2] + 3u) / 4u);

        const D3D12_RESOURCE_BARRIER toRead = CD3DX12_RESOURCE_BARRIER::Transition(
            writeState.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, kReadState);
        cl->ResourceBarrier(1, &toRead);
        m_readIndex = writeIndex;
        ++m_steps;
        return true;
    }
}
