#define NOMINMAX
#include "Renderer/Fluid/WaterFogSheet.h"

import Sasami.Common;
#include "Renderer/Fluid/FluidHeightfieldSim.h"
#include "Renderer/Resources/ShaderCompilationService.h"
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
        constexpr const char* kKernelEntries[4] = { "CS_Advect", "CS_Divergence", "CS_Jacobi", "CS_Project" };

        bool CreateUavBuffer(IRHIDevice& device, UINT64 size, D3D12_RESOURCE_STATES state, Resource& out)
        {
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_DEFAULT;
            D3D12_RESOURCE_DESC desc{};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width = size;
            desc.Height = desc.DepthOrArraySize = desc.MipLevels = 1;
            desc.SampleDesc.Count = 1;
            desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            return SUCCEEDED(device.CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, state, nullptr, out));
        }
    }

    WaterFogSheet::~WaterFogSheet()
    {
        if (m_cbMapped && m_cb.IsValid()) {
            m_cb.Unmap(0, nullptr);
        }
        m_cbMapped = nullptr;
    }

    void WaterFogSheet::SetSettings(const Renderer::Settings::WaterFogSettings& settings)
    {
        m_settings = settings;
        m_settings.density = (std::max)(settings.density, 0.0f);
        m_settings.height = (std::max)(settings.height, 0.01f);
        m_settings.rate = (std::max)(settings.rate, 0.0f);
        m_settings.tau = (std::max)(settings.tau, 0.05f);
        m_settings.windTau = (std::max)(settings.windTau, 0.01f);
        m_settings.noise = std::clamp(settings.noise, 0.0f, 1.0f);
        m_settings.res = std::clamp(settings.res, 8u, 512u);
        m_settings.jacobi = std::clamp((settings.jacobi + 1u) & ~1u, 0u, 200u);
        if (!m_settings.enabled) {
            // Start from rest the next time it is turned on.
            m_steps = 0u;
            m_needsReset = true;
        }
    }

    Renderer::Settings::WaterFogStats WaterFogSheet::GetStats() const
    {
        Renderer::Settings::WaterFogStats stats;
        stats.countX = m_countX;
        stats.countZ = m_countZ;
        stats.cellSize = m_cellSize;
        stats.steps = m_steps;
        return stats;
    }

    void WaterFogSheet::SetWind(const DynamicWindSources& winds, const float ambientWind[3])
    {
        m_simCB.windCount = winds.PackGpu(m_simCB.sources);
        for (int i = 0; i < 3; ++i) {
            m_simCB.ambientWind[i] = ambientWind[i];
        }
        m_simCB.ambientWind[3] = 0.0f;
    }

    void WaterFogSheet::SetVoxelWindField(const VoxelWindFieldBinding& binding)
    {
        m_voxelWind = binding;
        m_simCB.voxelWind = PackVoxelWindGrid(binding);
    }

    void WaterFogSheet::ComputeGrid(const FluidHeightfieldSim& water, uint32_t& countX, uint32_t& countZ, float& cell) const
    {
        // Same extent as the water grid (its nodes span (count - 1) * cell), square cells.
        const float extX = static_cast<float>((std::max)(water.GetCountX(), 2u) - 1u) * water.GetCellSize();
        const float extZ = static_cast<float>((std::max)(water.GetCountZ(), 2u) - 1u) * water.GetCellSize();
        const uint32_t res = (std::max)(m_settings.res, 8u);
        cell = (std::max)(extX, extZ) / static_cast<float>(res - 1u);
        countX = (std::max)(2u, static_cast<uint32_t>(std::ceil(extX / cell - 1e-3f)) + 1u);
        countZ = (std::max)(2u, static_cast<uint32_t>(std::ceil(extZ / cell - 1e-3f)) + 1u);
    }

    bool WaterFogSheet::CreatePipeline(IRHIDevice& device)
    {
        ID3D12Device* dev = device.GetDevice();
        if (!dev) {
            m_lastError = "no D3D12 device";
            return false;
        }
        // [0] b0 SimCB, [1] t0 state read, [2] u0 state write, [3] u1 pressure read, [4] u2 pressure write,
        // [5] u3 divergence, [6..9] t1-t4 voxel wind SDF / u / v / w. All root descriptors.
        // Built through IRhiDevice; the device owns the root signature and PSOs, this class borrows them.
        // CreateRhiPipelineLayout makes one root parameter per binding, in this order.
        auto rootDescriptor = [](RhiBindingType type, uint32_t reg) {
            RhiBindingRangeDesc b{};
            b.type = type;
            b.baseRegister = reg;
            b.inlineRootDescriptor = true;
            b.bufferResource = true;
            return b;
        };
        RhiBindingRangeDesc bindings[10] = {
            rootDescriptor(RhiBindingType::ConstantBuffer, 0),
            rootDescriptor(RhiBindingType::ShaderResource, 0),
        };
        for (uint32_t i = 0; i < 4; ++i) {
            bindings[2 + i] = rootDescriptor(RhiBindingType::UnorderedAccess, i);
            bindings[6 + i] = rootDescriptor(RhiBindingType::ShaderResource, 1 + i);
        }
        RhiPipelineLayoutDesc layoutDesc{};
        layoutDesc.bindings = bindings;
        layoutDesc.bindingCount = 10;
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
        for (int k = 0; k < KERNEL_COUNT; ++k) {
            std::vector<uint8_t> bytecode;
            if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc(
                    "Fluid", L"Compute/Fluid/WaterFogSheet_CS.hlsl", kKernelEntries[k], profile.c_str(), bytecode)) {
                m_lastError = std::string("shader compile failed: ") + kKernelEntries[k];
                return false;
            }
            RhiComputePipelineDesc desc{};
            desc.layout = layout;
            desc.shader.bytecode = bytecode.data();
            desc.shader.bytecodeSize = bytecode.size();
            desc.shader.entryPoint = kKernelEntries[k];
            desc.shader.stage = RhiShaderStageFlags::Compute;
            const RhiPipelineHandle pipeline = device.CreateRhiComputePipeline(desc);
            const RhiPipelineHandle bindable =
                pipeline.IsValid() ? device.GetBindablePipelineHandle(pipeline) : RhiPipelineHandle{};
            if (!bindable.IsValid()) {
                m_lastError = std::string("CreateRhiComputePipeline failed: ") + kKernelEntries[k];
                return false;
            }
            m_pso[k] = reinterpret_cast<ID3D12PipelineState*>(static_cast<uintptr_t>(bindable.id));
        }
        return true;
    }

    bool WaterFogSheet::AllocateBuffers(IRHIDevice& device, uint32_t countX, uint32_t countZ)
    {
        if (m_state[0].IsValid()) {
            device.WaitForGPU();   // a previous frame may still read or write the old buffers
        }
        const UINT64 cells = static_cast<UINT64>(countX) * countZ;
        for (int i = 0; i < 2; ++i) {
            m_state[i].Reset();
            m_pressure[i].Reset();
        }
        m_divergence.Reset();
        bool ok = true;
        for (int i = 0; i < 2; ++i) {
            ok = ok && CreateUavBuffer(device, cells * sizeof(float) * 4u, kReadState, m_state[i]);
            ok = ok && CreateUavBuffer(device, cells * sizeof(float), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, m_pressure[i]);
        }
        ok = ok && CreateUavBuffer(device, cells * sizeof(float), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, m_divergence);
        if (!ok) {
            m_lastError = "buffer allocation failed";
            m_countX = m_countZ = 0u;
            return false;
        }
        m_countX = countX;
        m_countZ = countZ;
        m_readIndex = 0;
        m_steps = 0u;
        m_needsReset = true;   // raw default heap: contents undefined until the reset step
        return true;
    }

    bool WaterFogSheet::PrepareFrame(IRHIDevice& device, const FluidHeightfieldSim& water)
    {
        if (!m_settings.enabled) {
            return true;
        }
        if (!m_pipelineTried) {
            m_pipelineTried = true;
            if (!CreatePipeline(device)) {
                DebugLog(("WaterFogSheet: " + m_lastError + "\n").c_str());
                m_pso[0] = nullptr;
                return false;
            }
            constexpr UINT64 kCbSize = sizeof(SimCBData) + sizeof(ShadeCBData);
            if (!ResourceUploadUtility::CreateUploadBuffer(device, kCbSize, m_cb, reinterpret_cast<void**>(&m_cbMapped))) {
                m_lastError = "constant buffer allocation failed";
                m_pso[0] = nullptr;
                return false;
            }
            std::memset(m_cbMapped, 0, kCbSize);
        }
        if (!m_pso[0] || !m_cbMapped) {
            return false;
        }
        uint32_t countX = 0u;
        uint32_t countZ = 0u;
        float cell = 1.0f;
        ComputeGrid(water, countX, countZ, cell);
        m_cellSize = cell;
        m_originX = water.GetOriginX();
        m_originZ = water.GetOriginZ();
        if (countX != m_countX || countZ != m_countZ || !m_state[0].IsValid()) {
            return AllocateBuffers(device, countX, countZ);
        }
        return true;
    }

    D3D12_GPU_VIRTUAL_ADDRESS WaterFogSheet::GetStateGpuVA() const
    {
        return m_state[m_readIndex].IsValid() ? m_state[m_readIndex].GetGPUVirtualAddress() : 0u;
    }

    D3D12_GPU_VIRTUAL_ADDRESS WaterFogSheet::GetShadeCBGpuVA() const
    {
        return m_cb.IsValid() ? m_cb.GetGPUVirtualAddress() + sizeof(SimCBData) : 0u;
    }

    bool WaterFogSheet::Update(float dt, CommandList& cmdList, const FluidHeightfieldSim& water)
    {
        if (!m_settings.enabled || !m_pso[0] || !m_cbMapped || m_countX == 0u || !m_state[0].IsValid()) {
            return true;
        }
        ID3D12GraphicsCommandList* cl = cmdList.Get();
        if (!cl) {
            return false;
        }
        dt = std::clamp(dt, 0.0f, 0.1f);
        m_time = std::fmod(m_time + dt, 3600.0f);

        m_simCB.originX = m_originX;
        m_simCB.originZ = m_originZ;
        m_simCB.cellSize = m_cellSize;
        m_simCB.invCellSize = 1.0f / m_cellSize;
        m_simCB.countX = m_countX;
        m_simCB.countZ = m_countZ;
        m_simCB.dt = dt;
        m_simCB.windRelax = 1.0f - std::exp(-dt / m_settings.windTau);
        m_simCB.decay = std::exp(-dt / m_settings.tau);
        m_simCB.rate = m_settings.rate;
        m_simCB.noise = m_settings.noise;
        m_simCB.time = m_time;
        m_simCB.surfaceHeight = water.GetSurfaceHeight();
        m_simCB.reset = m_needsReset ? 1u : 0u;
        std::memcpy(m_cbMapped, &m_simCB, sizeof(m_simCB));
        m_needsReset = false;

        // Shade CB: describes the state this Update leaves in the read buffer (sampled from next frame on).
        ShadeCBData shade{};
        shade.sheetGrid[0] = m_originX;
        shade.sheetGrid[1] = m_originZ;
        shade.sheetGrid[2] = 1.0f / m_cellSize;
        shade.sheetCount[0] = m_countX;
        shade.sheetCount[1] = m_countZ;
        shade.waterGrid[0] = water.GetOriginX();
        shade.waterGrid[1] = water.GetOriginZ();
        shade.waterGrid[2] = 1.0f / water.GetCellSize();
        shade.waterGrid[3] = water.GetSurfaceHeight();
        shade.waterCount[0] = water.GetCountX();
        shade.waterCount[1] = water.GetCountZ();
        shade.waterCount[2] = water.GetCurrentHeightGpuVA() != 0u ? 1u : 0u;
        shade.params[0] = m_settings.density;
        shade.params[1] = 1.0f / m_settings.height;
        shade.params[2] = m_settings.height * 8.0f;   // exp(-8) ~ 3e-4: nothing visible above this
        std::memcpy(m_cbMapped + sizeof(SimCBData), &shade, sizeof(shade));

        const int writeIndex = 1 - m_readIndex;
        Resource& readState = m_state[m_readIndex];
        Resource& writeState = m_state[writeIndex];
        const D3D12_GPU_VIRTUAL_ADDRESS cbGpu = m_cb.GetGPUVirtualAddress();

        const D3D12_RESOURCE_BARRIER toWrite = CD3DX12_RESOURCE_BARRIER::Transition(
            writeState.Get(), kReadState, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        cl->ResourceBarrier(1, &toWrite);

        cl->SetComputeRootSignature(m_rootSig);
        cl->SetComputeRootConstantBufferView(0, cbGpu);
        cl->SetComputeRootShaderResourceView(1, readState.GetGPUVirtualAddress());
        cl->SetComputeRootUnorderedAccessView(2, writeState.GetGPUVirtualAddress());
        cl->SetComputeRootUnorderedAccessView(3, m_pressure[0].GetGPUVirtualAddress());
        cl->SetComputeRootUnorderedAccessView(4, m_pressure[1].GetGPUVirtualAddress());
        cl->SetComputeRootUnorderedAccessView(5, m_divergence.GetGPUVirtualAddress());
        {
            const bool voxelWindOn = m_simCB.voxelWind.dims[3] != 0u && m_voxelWind.IsValid();
            for (UINT i = 0; i < 4; ++i) {
                const D3D12_GPU_VIRTUAL_ADDRESS va = voxelWindOn
                    ? static_cast<D3D12_GPU_VIRTUAL_ADDRESS>(m_voxelWind.buffers[i])
                    : readState.GetGPUVirtualAddress();
                cl->SetComputeRootShaderResourceView(6 + i, va);
            }
        }

        const UINT groupsX = (m_countX + 7u) / 8u;
        const UINT groupsZ = (m_countZ + 7u) / 8u;
        const D3D12_RESOURCE_BARRIER uavAll[4] = {
            CD3DX12_RESOURCE_BARRIER::UAV(writeState.Get()),
            CD3DX12_RESOURCE_BARRIER::UAV(m_pressure[0].Get()),
            CD3DX12_RESOURCE_BARRIER::UAV(m_pressure[1].Get()),
            CD3DX12_RESOURCE_BARRIER::UAV(m_divergence.Get()),
        };
        auto dispatch = [&](int kernel) {
            cl->SetPipelineState(m_pso[kernel]);
#if defined(_DEBUG)
            DebugIncrementDispatchCount();
#endif
            cl->Dispatch(groupsX, groupsZ, 1);
            cl->ResourceBarrier(4, uavAll);
        };

        dispatch(0);   // advect + wind + generation -> writeState
        dispatch(1);   // divergence of writeState (and pressure reset on the first step)
        // Jacobi: u1 -> u2, then the pair is swapped; an even count ends in pressure[0] again.
        for (uint32_t i = 0; i < m_settings.jacobi; ++i) {
            const int src = static_cast<int>(i & 1u);
            cl->SetComputeRootUnorderedAccessView(3, m_pressure[src].GetGPUVirtualAddress());
            cl->SetComputeRootUnorderedAccessView(4, m_pressure[1 - src].GetGPUVirtualAddress());
            dispatch(2);
        }
        cl->SetComputeRootUnorderedAccessView(3, m_pressure[0].GetGPUVirtualAddress());
        cl->SetComputeRootUnorderedAccessView(4, m_pressure[1].GetGPUVirtualAddress());
        dispatch(3);   // writeState.u -= grad p

        const D3D12_RESOURCE_BARRIER toRead = CD3DX12_RESOURCE_BARRIER::Transition(
            writeState.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, kReadState);
        cl->ResourceBarrier(1, &toRead);
        m_readIndex = writeIndex;
        ++m_steps;
        return true;
    }
}
