#include "Renderer/Fluid/GpuParticleVolumeSplatter.h"

#include "Foundation/Tools/DebugOutput.h"
#include "Renderer/Resources/ShaderCompilationService.h"
#include "Renderer/Voxel/GpuVoxelBuffers.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

namespace SasamiEngine::Render::Fluid
{
    namespace
    {
        using namespace Voxel::GpuVoxelBuffers;

        constexpr uint32_t CLEAR_GROUP_SIZE = 256;
        constexpr uint32_t SPLAT_GROUP_SIZE = 64;
        constexpr uint32_t PACK_GROUP_SIZE = 256;
        constexpr uint32_t MAX_GROUPS_X = 65535;   // mirrored by MAX_GROUPS_X in the shader
        constexpr uint32_t CONSTANT_SLOT_BYTES = 256;
        constexpr uint32_t ACCUMULATOR_STRIDE = sizeof(uint32_t);
        constexpr uint32_t CHANNELS_PER_CELL = 4;
        constexpr uint32_t CELL_STRIDE = sizeof(float) * 4;
        constexpr uint32_t MIN_PARTICLE_CAPACITY = 1024;
        constexpr uint64_t MIN_CELL_CAPACITY = 4096;
        constexpr float FIXED_SCALE = 65536.0f;

        // Binding slots of the shared root layout.
        constexpr uint32_t SLOT_CONSTANTS = 0;
        constexpr uint32_t SLOT_PARTICLES = 1;
        constexpr uint32_t SLOT_ACCUMULATORS = 2;
        constexpr uint32_t SLOT_CELLS = 3;
        constexpr uint32_t BINDING_COUNT = 4;

        // Mirrors SplatConstants in ParticleVolumeSplat_CS.hlsl.
        struct SplatConstantsGpu
        {
            float origin[3];
            float cellSize;
            uint32_t dims[3];
            uint32_t particleCount;
            uint32_t cellCount;
            float smokeDensityCap;
            float fixedScale;
            uint32_t pad;
        };
        static_assert(sizeof(SplatConstantsGpu) <= CONSTANT_SLOT_BYTES, "constants must fit the 256 B slot");

        RhiDispatchDesc MakeDispatch(uint64_t threads, uint32_t groupSize)
        {
            const uint64_t groups = (std::max<uint64_t>)((threads + groupSize - 1) / groupSize, 1);
            RhiDispatchDesc dispatch{};
            dispatch.groupCountX = static_cast<uint32_t>((std::min<uint64_t>)(groups, MAX_GROUPS_X));
            dispatch.groupCountY = static_cast<uint32_t>((groups + MAX_GROUPS_X - 1) / MAX_GROUPS_X);
            dispatch.groupCountZ = 1;
            return dispatch;
        }

        uint64_t CellCountOf(const SplatGridDesc& desc)
        {
            return uint64_t(desc.dims[0]) * desc.dims[1] * desc.dims[2];
        }
    }

    bool GpuParticleVolumeSplatter::Initialize(IRhiDevice& device)
    {
        if (m_device != nullptr)
        {
            return true;
        }
        if (device.GetRhiBackendApi() != RhiBackendApi::DirectX12)
        {
            return false;
        }
        m_device = &device;
        if (!CreatePipelines())
        {
            DebugLog("GpuParticleVolumeSplatter::Initialize: pipeline creation failed.\n");
            Shutdown();
            return false;
        }
        for (RhiBufferHandle& slot : m_constantRing)
        {
            slot = device.CreateRhiBuffer(
                MakeBufferDesc(CONSTANT_SLOT_BYTES, 0, RhiBufferUsageFlags::Constant, RhiMemoryUsage::CpuToGpu,
                               RhiResourceState::ShaderResource),
                nullptr);
            if (!slot.IsValid())
            {
                DebugLog("GpuParticleVolumeSplatter::Initialize: constant buffer creation failed.\n");
                Shutdown();
                return false;
            }
        }
        return true;
    }

    void GpuParticleVolumeSplatter::Shutdown()
    {
        if (m_device != nullptr)
        {
            m_device->WaitForRhiIdle();
            for (RhiBufferHandle& slot : m_particleRing)
            {
                if (slot.IsValid()) m_device->DestroyRhiResource(slot);
            }
            for (RhiBufferHandle& slot : m_constantRing)
            {
                if (slot.IsValid()) m_device->DestroyRhiResource(slot);
            }
            if (m_accumulators.IsValid()) m_device->DestroyRhiResource(m_accumulators);
            if (m_cells.IsValid()) m_device->DestroyRhiResource(m_cells);
        }
        for (RhiBufferHandle& slot : m_particleRing) slot = {};
        for (RhiBufferHandle& slot : m_constantRing) slot = {};
        m_accumulators = {};
        m_cells = {};
        m_layout = {};
        m_layoutBindable = {};
        m_clearPipeline = {};
        m_splatPipeline = {};
        m_packPipeline = {};
        m_particleCapacity = 0;
        m_cellCapacity = 0;
        m_cellsReadable = false;
        m_current = 0;
        m_count = 0;
        m_version = ~0ull;
        m_hasData = false;
        m_desc = SplatGridDesc();
        m_device = nullptr;
    }

    bool GpuParticleVolumeSplatter::CreatePipelines()
    {
        RhiBindingRangeDesc bindings[BINDING_COUNT]{};
        for (uint32_t i = 0; i < BINDING_COUNT; ++i)
        {
            bindings[i].visibility = RhiShaderStageFlags::Compute;
            bindings[i].baseRegister = 0;
            bindings[i].registerSpace = 0;
            bindings[i].descriptorCount = 1;
            bindings[i].inlineRootDescriptor = true;
            bindings[i].bufferResource = true;
        }
        bindings[SLOT_CONSTANTS].type = RhiBindingType::ConstantBuffer;   // b0
        bindings[SLOT_PARTICLES].type = RhiBindingType::ShaderResource;   // t0
        bindings[SLOT_ACCUMULATORS].type = RhiBindingType::UnorderedAccess;   // u0
        bindings[SLOT_CELLS].type = RhiBindingType::UnorderedAccess;
        bindings[SLOT_CELLS].baseRegister = 1;   // u1

        RhiPipelineLayoutDesc layoutDesc{};
        layoutDesc.bindings = bindings;
        layoutDesc.bindingCount = BINDING_COUNT;
        layoutDesc.allowInputAssembler = false;
        m_layout = m_device->CreateRhiPipelineLayout(layoutDesc);
        if (!m_layout.IsValid())
        {
            return false;
        }
        m_layoutBindable = m_device->GetBindablePipelineLayoutHandle(m_layout);
        if (!m_layoutBindable.IsValid())
        {
            return false;
        }

        struct Entry
        {
            const char* name;
            RhiPipelineHandle* pipeline;
        };
        const Entry entries[] = {
            { "ClearCS", &m_clearPipeline },
            { "SplatCS", &m_splatPipeline },
            { "PackCS", &m_packPipeline },
        };
        for (const Entry& entry : entries)
        {
            std::vector<uint8_t> bytecode;
            if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc(
                    "ParticleVolumeSplat", L"Fluid/ParticleVolumeSplat_CS.hlsl", entry.name, "cs_6_6", bytecode)
                || bytecode.empty())
            {
                DebugLog("GpuParticleVolumeSplatter: failed to compile ParticleVolumeSplat_CS.hlsl.\n");
                return false;
            }
            RhiShaderModuleDesc shaderDesc{};
            shaderDesc.bytecode = bytecode.data();
            shaderDesc.bytecodeSize = bytecode.size();
            shaderDesc.entryPoint = entry.name;
            shaderDesc.stage = RhiShaderStageFlags::Compute;
            if (!m_device->CreateRhiShaderModule(shaderDesc).IsValid())
            {
                return false;
            }
            RhiComputePipelineDesc pipelineDesc{};
            pipelineDesc.layout = m_layout;
            pipelineDesc.shader = shaderDesc;
            const RhiPipelineHandle pipeline = m_device->CreateRhiComputePipeline(pipelineDesc);
            if (!pipeline.IsValid())
            {
                return false;
            }
            *entry.pipeline = m_device->GetBindablePipelineHandle(pipeline);
            if (!entry.pipeline->IsValid())
            {
                return false;
            }
        }
        return true;
    }

    bool GpuParticleVolumeSplatter::EnsureParticleCapacity(uint32_t count)
    {
        if (count <= m_particleCapacity)
        {
            return true;
        }
        // Slots still in flight may be read by the GPU; wait before releasing them.
        m_device->WaitForRhiIdle();
        for (RhiBufferHandle& slot : m_particleRing)
        {
            if (slot.IsValid()) m_device->DestroyRhiResource(slot);
            slot = {};
        }
        m_particleCapacity = 0;
        const uint32_t capacity = (std::max)(count + count / 2, MIN_PARTICLE_CAPACITY);
        for (RhiBufferHandle& slot : m_particleRing)
        {
            slot = m_device->CreateRhiBuffer(
                MakeBufferDesc(uint64_t(capacity) * sizeof(ParticleVolumeParticle), sizeof(ParticleVolumeParticle),
                               RhiBufferUsageFlags::ShaderResource | RhiBufferUsageFlags::Structured,
                               RhiMemoryUsage::CpuToGpu, RhiResourceState::ShaderResource),
                nullptr);
            if (!slot.IsValid())
            {
                DebugLog("GpuParticleVolumeSplatter: particle buffer creation failed.\n");
                return false;
            }
        }
        m_particleCapacity = capacity;
        return true;
    }

    bool GpuParticleVolumeSplatter::EnsureCellCapacity(uint64_t cellCount)
    {
        if (cellCount <= m_cellCapacity)
        {
            return true;
        }
        m_device->WaitForRhiIdle();
        if (m_accumulators.IsValid()) m_device->DestroyRhiResource(m_accumulators);
        if (m_cells.IsValid()) m_device->DestroyRhiResource(m_cells);
        m_accumulators = {};
        m_cells = {};
        m_cellCapacity = 0;
        m_cellsReadable = false;

        const uint64_t capacity = (std::max)(cellCount + cellCount / 2, MIN_CELL_CAPACITY);
        m_accumulators = m_device->CreateRhiBuffer(
            MakeBufferDesc(capacity * CHANNELS_PER_CELL * ACCUMULATOR_STRIDE, ACCUMULATOR_STRIDE,
                           RhiBufferUsageFlags::UnorderedAccess | RhiBufferUsageFlags::Structured,
                           RhiMemoryUsage::GpuOnly, RhiResourceState::UnorderedAccess),
            nullptr);
        m_cells = m_device->CreateRhiBuffer(
            MakeBufferDesc(capacity * CELL_STRIDE, CELL_STRIDE,
                           RhiBufferUsageFlags::ShaderResource | RhiBufferUsageFlags::UnorderedAccess
                               | RhiBufferUsageFlags::Structured | RhiBufferUsageFlags::CopySource,
                           RhiMemoryUsage::GpuOnly, RhiResourceState::UnorderedAccess),
            nullptr);
        if (!m_accumulators.IsValid() || !m_cells.IsValid())
        {
            DebugLog("GpuParticleVolumeSplatter: cell buffer creation failed.\n");
            if (m_accumulators.IsValid()) m_device->DestroyRhiResource(m_accumulators);
            if (m_cells.IsValid()) m_device->DestroyRhiResource(m_cells);
            m_accumulators = {};
            m_cells = {};
            return false;
        }
        m_cellCapacity = capacity;
        return true;
    }

    bool GpuParticleVolumeSplatter::SetParticles(const SplatGridDesc& desc, const ParticleVolumeParticle* particles,
                                                 uint32_t count, float smokeDensityCap, uint64_t version)
    {
        if (m_device == nullptr)
        {
            return false;
        }
        if (version == m_version && m_hasData)
        {
            return true;
        }
        const uint64_t cellCount = CellCountOf(desc);
        if (count == 0 || particles == nullptr || cellCount == 0 || cellCount > 0xffffffffull)
        {
            m_hasData = false;
            m_version = version;
            return true;
        }
        if (!EnsureParticleCapacity(count) || !EnsureCellCapacity(cellCount))
        {
            m_hasData = false;
            return false;
        }

        const uint32_t next = (m_current + 1) % RING_SIZE;
        SplatConstantsGpu constants{};
        std::memcpy(constants.origin, desc.origin, sizeof(constants.origin));
        constants.cellSize = desc.cellSize;
        std::memcpy(constants.dims, desc.dims, sizeof(constants.dims));
        constants.particleCount = count;
        constants.cellCount = static_cast<uint32_t>(cellCount);
        constants.smokeDensityCap = smokeDensityCap;
        constants.fixedScale = FIXED_SCALE;
        if (!m_device->UpdateRhiBuffer(m_particleRing[next], 0, particles, uint64_t(count) * sizeof(ParticleVolumeParticle))
            || !m_device->UpdateRhiBuffer(m_constantRing[next], 0, &constants, sizeof(constants)))
        {
            m_hasData = false;
            return false;
        }

        m_current = next;
        m_count = count;
        m_desc = desc;
        m_version = version;
        m_hasData = true;
        return true;
    }

    RhiGpuAddress GpuParticleVolumeSplatter::Record(IRhiCommandEncoder& enc)
    {
        if (m_device == nullptr || !m_hasData)
        {
            return 0;
        }
        const RhiGpuAddress constantsAddress = m_device->GetRhiBufferGpuAddress(m_constantRing[m_current]);
        const RhiGpuAddress particlesAddress = m_device->GetRhiBufferGpuAddress(m_particleRing[m_current]);
        const RhiGpuAddress accumulatorsAddress = m_device->GetRhiBufferGpuAddress(m_accumulators);
        const RhiGpuAddress cellsAddress = m_device->GetRhiBufferGpuAddress(m_cells);
        if (constantsAddress == 0 || particlesAddress == 0 || accumulatorsAddress == 0 || cellsAddress == 0)
        {
            DebugLog("GpuParticleVolumeSplatter::Record: a buffer has no GPU address.\n");
            return 0;
        }

        enc.BeginDebugLabel("ParticleVolume.Splat");
        if (m_cellsReadable)
        {
            RhiResourceTransitionDesc toUav{};
            toUav.resource = m_cells;
            toUav.before = RhiResourceState::ShaderResource;
            toUav.after = RhiResourceState::UnorderedAccess;
            enc.TransitionResources(&toUav, 1);
        }

        enc.SetComputePipelineLayout(m_layoutBindable);
        enc.SetComputeConstantBufferView(SLOT_CONSTANTS, constantsAddress);
        enc.SetComputeShaderResourceView(SLOT_PARTICLES, particlesAddress);
        enc.SetComputeUnorderedAccessView(SLOT_ACCUMULATORS, accumulatorsAddress);
        enc.SetComputeUnorderedAccessView(SLOT_CELLS, cellsAddress);

        const uint64_t cellCount = CellCountOf(m_desc);
        enc.SetComputePipeline(m_clearPipeline);
        enc.Dispatch(MakeDispatch(cellCount, CLEAR_GROUP_SIZE));
        enc.UavBarrier(&m_accumulators, 1);

        enc.SetComputePipeline(m_splatPipeline);
        enc.Dispatch(MakeDispatch(m_count, SPLAT_GROUP_SIZE));
        enc.UavBarrier(&m_accumulators, 1);

        enc.SetComputePipeline(m_packPipeline);
        enc.Dispatch(MakeDispatch(cellCount, PACK_GROUP_SIZE));

        RhiResourceTransitionDesc toSrv{};
        toSrv.resource = m_cells;
        toSrv.before = RhiResourceState::UnorderedAccess;
        toSrv.after = RhiResourceState::ShaderResource;
        enc.TransitionResources(&toSrv, 1);
        enc.EndDebugLabel();
        m_cellsReadable = true;
        return cellsAddress;
    }

    bool GpuParticleVolumeSplatter::CompareWithCpu(const float* cpuCells, uint64_t cellCount, float outMaxError[4])
    {
        if (m_device == nullptr || !m_cellsReadable || cpuCells == nullptr || cellCount == 0
            || cellCount != CellCountOf(m_desc))
        {
            return false;
        }

        const uint64_t bytes = cellCount * CELL_STRIDE;
        BufferGuard guard(*m_device);
        const RhiBufferHandle readback = guard.Create(
            MakeBufferDesc(bytes, 0, RhiBufferUsageFlags::CopyDest, RhiMemoryUsage::GpuToCpu,
                           RhiResourceState::CopyDest),
            nullptr);
        if (!readback.IsValid())
        {
            return false;
        }

        std::unique_ptr<IRhiCommandEncoder> encoder = m_device->CreateCommandEncoder(RhiQueueType::Graphics);
        if (!encoder)
        {
            return false;
        }
        RhiResourceTransitionDesc toCopy{};
        toCopy.resource = m_cells;
        toCopy.before = RhiResourceState::ShaderResource;
        toCopy.after = RhiResourceState::CopySource;
        encoder->TransitionResources(&toCopy, 1);
        RhiBufferCopyDesc copy{};
        copy.source = m_cells;
        copy.destination = readback;
        copy.sizeInBytes = bytes;
        encoder->CopyBuffer(copy);
        RhiResourceTransitionDesc toSrv{};
        toSrv.resource = m_cells;
        toSrv.before = RhiResourceState::CopySource;
        toSrv.after = RhiResourceState::ShaderResource;
        encoder->TransitionResources(&toSrv, 1);

        if (!m_device->WaitForRhiIdle() || !m_device->SubmitCommandEncoder(*encoder, RhiQueueType::Graphics)
            || !m_device->WaitForRhiIdle())
        {
            return false;
        }

        std::vector<float> gpuCells(size_t(cellCount) * 4);
        if (!m_device->ReadRhiBuffer(readback, 0, gpuCells.data(), bytes))
        {
            return false;
        }
        for (int c = 0; c < 4; ++c)
        {
            outMaxError[c] = 0.0f;
        }
        // The attributes (soot, flame age) are weighted means sum(d*a)/sum(d). Where the density is a few fixed
        // point steps, that ratio is decided by the rounding of each term and can differ by anything up to 1, but
        // such cells are invisible; compare the attributes only where the CPU density is above this threshold.
        constexpr float ATTRIBUTE_DENSITY_THRESHOLD = 1e-3f;
        for (size_t i = 0; i < gpuCells.size(); ++i)
        {
            const size_t channel = i & 3;
            if ((channel == 1 || channel == 3) && cpuCells[i - 1] <= ATTRIBUTE_DENSITY_THRESHOLD)
            {
                continue;
            }
            const float error = std::fabs(gpuCells[i] - cpuCells[i]);
            outMaxError[channel] = (std::max)(outMaxError[channel], error);
        }
        return true;
    }
}
