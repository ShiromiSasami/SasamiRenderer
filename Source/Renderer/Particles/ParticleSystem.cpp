#define NOMINMAX
#include "Renderer/Particles/ParticleSystem.h"

import Sasami.Common;
#include "Renderer/Resources/ShaderCompilationService.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace SasamiEngine::inline Renderer::Particles
{
    namespace
    {
        // Buffer read state shared by the render pass's vertex-shader SRV (t0): the buffer
        // is only bounced to UnorderedAccess while the compute dispatch is writing it.
        // ShaderResource is PIXEL | NON_PIXEL_SHADER_RESOURCE on DX12.
        constexpr RhiResourceState kReadState = RhiResourceState::ShaderResource;

        bool CompileCS(ID3D12Device* dev, const wchar_t* relPath, const char* entry, std::vector<uint8_t>& outBytecode)
        {
            const std::string profileNarrow =
                "cs_" + ShaderCompilationService::ResolveEffectiveShaderModel(dev, "6_6");
            return ShaderCompilationService::GetOrCompileShaderBytecodeDxc(
                "Particles", relPath, entry, profileNarrow.c_str(), outBytecode);
        }

    } // anonymous namespace

    // =========================================================================
    // Constructor / Destructor
    // =========================================================================

    ParticleSystem::ParticleSystem() = default;

    ParticleSystem::~ParticleSystem()
    {
        if (m_device) {
            if (m_cbBufferHandle.IsValid()) m_device->DestroyRhiResource(m_cbBufferHandle);
            if (m_bufferHandle.IsValid()) m_device->DestroyRhiResource(m_bufferHandle);
        }
        m_cbBufferHandle = {};
        m_bufferHandle = {};
    }

    // =========================================================================
    // SetCapacity
    // =========================================================================

    void ParticleSystem::SetCapacity(uint32_t capacity)
    {
        m_capacity = std::max(1u, capacity);
    }

    // =========================================================================
    // Initialize
    // =========================================================================

    bool ParticleSystem::Initialize(IRHIDevice& device)
    {
        if (m_initialized) return true;
        m_device = &device;

        // CompileCS resolves the shader model from the D3D12 device; other backends stop here.
        if (!device.GetDevice()) return false;

        // ---- Upload CB: single 256-byte slot for ParticleUpdateCBData, rewritten by each Update ----
        const ParticleUpdateCBData zeroCb{};
        RhiBufferDesc cbDesc{};
        cbDesc.sizeInBytes = sizeof(ParticleUpdateCBData);
        cbDesc.strideInBytes = 0u;
        cbDesc.usage = RhiBufferUsageFlags::Constant;
        cbDesc.memoryUsage = RhiMemoryUsage::CpuToGpu;
        cbDesc.initialState = RhiResourceState::Common;
        m_cbBufferHandle = device.CreateRhiBuffer(cbDesc, &zeroCb);
        if (!m_cbBufferHandle.IsValid()) return false;

        // ---- Allocate particle buffer ----
        if (!AllocateBuffer(device)) return false;

        // ---- Compile shader + create pipeline ----
        if (!CreatePipeline(device)) {
            DebugLog(("ParticleSystem: CreatePipeline failed (" + m_lastPipelineError +
                      ") - particle sim will be disabled.\n").c_str());
            // Non-fatal: particle sim disabled but buffers/bindings remain valid (empty buffer).
        }

        m_initialized = true;
        return true;
    }

    // =========================================================================
    // AllocateBuffer
    // Allocates (or reallocates) the particle buffer, zero-initialized (all dead
    // particles, life=0), and leaves it in the steady-state read state.
    // =========================================================================

    bool ParticleSystem::AllocateBuffer(IRHIDevice& device)
    {
        if (m_capacity == 0u) return false;

        const uint64_t bufSize = static_cast<uint64_t>(m_capacity) * sizeof(Particle);
        std::vector<Particle> zeroData(static_cast<size_t>(m_capacity));

        if (m_bufferHandle.IsValid()) {
            // Reallocation (capacity change) may run mid-simulation while a previous
            // frame's compute dispatch is still reading/writing this buffer on the GPU.
            // Flush before destroying to avoid freeing a resource still in flight.
            device.WaitForRhiIdle();
            device.DestroyRhiResource(m_bufferHandle);
        }
        m_bufferHandle = {};
        m_bufferCapacity = 0u;

        RhiBufferDesc rhiDesc{};
        rhiDesc.sizeInBytes = bufSize;
        rhiDesc.strideInBytes = sizeof(Particle);
        rhiDesc.usage = RhiBufferUsageFlags::Structured |
                        RhiBufferUsageFlags::ShaderResource |
                        RhiBufferUsageFlags::UnorderedAccess |
                        RhiBufferUsageFlags::CopySource |
                        RhiBufferUsageFlags::CopyDest;
        rhiDesc.memoryUsage = RhiMemoryUsage::GpuOnly;
        // The staging upload transitions CopyDest -> initialState and waits for the GPU.
        rhiDesc.initialState = kReadState;
        const RhiBufferHandle buffer = device.CreateRhiBuffer(rhiDesc, zeroData.data());
        if (!buffer.IsValid()) return false;

        m_bufferHandle = buffer;
        m_bufferCapacity = m_capacity;
        return true;
    }

    RhiGpuAddress ParticleSystem::GetParticleBufferGpuVA() const
    {
        return (m_device && m_bufferHandle.IsValid()) ? m_device->GetRhiBufferGpuAddress(m_bufferHandle) : 0u;
    }

    // =========================================================================
    // CreatePipeline
    // =========================================================================

    bool ParticleSystem::CreatePipeline(IRHIDevice& device)
    {
        ID3D12Device* dev = device.GetDevice();
        if (!dev) return false;

        // Root signature:
        //  [0] Root CBV (b0): ParticleUpdateCB
        //  [1] Root UAV (u0): particle buffer
        // Built through IRhiDevice; the device owns the root signature and PSO, this class borrows them.
        // CreateRhiPipelineLayout makes one root parameter per binding, in this order.
        RhiBindingRangeDesc bindings[2]{};
        bindings[0].type = RhiBindingType::ConstantBuffer;
        bindings[0].inlineRootDescriptor = true;
        bindings[0].bufferResource = true;
        bindings[1].type = RhiBindingType::UnorderedAccess;
        bindings[1].inlineRootDescriptor = true;
        bindings[1].bufferResource = true;
        RhiPipelineLayoutDesc layoutDesc{};
        layoutDesc.bindings = bindings;
        layoutDesc.bindingCount = 2;
        layoutDesc.allowInputAssembler = false;
        const RhiPipelineLayoutHandle layout = device.CreateRhiPipelineLayout(layoutDesc);
        const RhiPipelineLayoutHandle bindableLayout =
            layout.IsValid() ? device.GetBindablePipelineLayoutHandle(layout) : RhiPipelineLayoutHandle{};
        if (!bindableLayout.IsValid()) {
            m_lastPipelineError = "RootSignature: CreateRhiPipelineLayout failed";
            return false;
        }
        m_layout = bindableLayout;

        std::vector<uint8_t> cs;
        if (!CompileCS(dev, L"Particles/ParticleUpdate_CS.hlsl", "CSMain", cs)) {
            m_lastPipelineError = "ShaderCompile: ShaderCompilationService: failed to compile shader";
            return false;
        }
        RhiComputePipelineDesc desc{};
        desc.layout = layout;
        desc.shader.bytecode = cs.data();
        desc.shader.bytecodeSize = cs.size();
        desc.shader.entryPoint = "CSMain";
        desc.shader.stage = RhiShaderStageFlags::Compute;
        const RhiPipelineHandle pipeline = device.CreateRhiComputePipeline(desc);
        const RhiPipelineHandle bindable =
            pipeline.IsValid() ? device.GetBindablePipelineHandle(pipeline) : RhiPipelineHandle{};
        if (!bindable.IsValid()) {
            m_lastPipelineError = "PSO: CreateRhiComputePipeline failed";
            return false;
        }
        m_pipeline = bindable;
        return true;
    }

    // =========================================================================
    // FillUpdateCB
    // =========================================================================

    void ParticleSystem::FillUpdateCB(float dt, uint32_t emitCount, ParticleUpdateCBData& out)
    {
        out.deltaTime = dt;
        out.gravity   = m_gravity;
        out.drag      = m_drag;
        out.capacity  = m_capacity;

        out.emitCursor = m_emitCursor;
        out.emitCount  = emitCount;
        out.lifeMin    = m_lifeMin;
        out.lifeMax    = m_lifeMax;

        out.sizeMin     = m_sizeMin;
        out.sizeMax     = m_sizeMax;
        out.emitSpeed   = m_emitSpeed;
        out.emitSpread  = m_emitSpread;

        out.emitOriginX = m_emitOriginX;
        out.emitOriginY = m_emitOriginY;
        out.emitOriginZ = m_emitOriginZ;
        out.emitRadius  = m_emitRadius;

        memcpy(out.colorStart, m_colorStart, sizeof(out.colorStart));
        memcpy(out.colorEnd, m_colorEnd, sizeof(out.colorEnd));

        out.frameSeed = m_frameCounter;
        out.pad1[0] = out.pad1[1] = out.pad1[2] = 0.0f;
    }

    // =========================================================================
    // Update
    // =========================================================================

    bool ParticleSystem::PrepareFrame(IRHIDevice& device)
    {
        if (!m_initialized || !m_pipeline.IsValid() || !m_enabled) return true;
        if (m_capacity != m_bufferCapacity) {
            return AllocateBuffer(device);
        }
        return true;
    }

    bool ParticleSystem::Update(float dt, IRhiCommandEncoder& encoder)
    {
        if (!m_initialized || !m_pipeline.IsValid() || !m_enabled) {
            if (m_initialized && !m_pipeline.IsValid() && !m_psoMissingLogged) {
                m_psoMissingLogged = true;
                DebugLog("ParticleSystem::Update: pipeline is missing (shader compile failed). Particle sim will not proceed.\n");
            }
            return true;
        }

        // Buffer (re)allocation happens in PrepareFrame(), called earlier in the frame
        // before the render graph records any reads of the particle buffer.
        if (m_capacity != m_bufferCapacity) return false;
        if (m_capacity == 0u) return true;

        const RhiGpuAddress bufferAddress = GetParticleBufferGpuVA();
        const RhiGpuAddress cbAddress = m_device->GetRhiBufferGpuAddress(m_cbBufferHandle);
        if (bufferAddress == 0u || cbAddress == 0u) return false;

        // Commit the emit budget only once the constants reached the GPU-visible buffer.
        const float emitBudget = m_emitAccumulator + m_emissionRate * dt;
        const uint32_t emitCount = std::min<uint32_t>(static_cast<uint32_t>(emitBudget), m_capacity);

        ParticleUpdateCBData cbData{};
        FillUpdateCB(dt, emitCount, cbData);
        if (!m_device->UpdateRhiBuffer(m_cbBufferHandle, 0u, &cbData, sizeof(cbData))) return false;
        m_emitAccumulator = emitBudget - static_cast<float>(emitCount);

        // ---- Transition particle buffer: read state → UNORDERED_ACCESS ----
        RhiResourceTransitionDesc toUav{};
        toUav.resource = m_bufferHandle;
        toUav.before = kReadState;
        toUav.after = RhiResourceState::UnorderedAccess;
        encoder.TransitionResources(&toUav, 1);

        // ---- Dispatch ----
        encoder.SetComputePipeline(m_pipeline);
        encoder.SetComputePipelineLayout(m_layout);
        encoder.SetComputeConstantBufferView(0, cbAddress);
        encoder.SetComputeUnorderedAccessView(1, bufferAddress);

        // [numthreads(64,1,1)] in ParticleUpdate_CS.hlsl
        RhiDispatchDesc dispatch{};
        dispatch.groupCountX = (m_capacity + 63u) / 64u;
#if defined(_DEBUG)
        DebugIncrementDispatchCount();
#endif
        encoder.Dispatch(dispatch);

        // ---- UAV barrier (ensure writes are visible) ----
        encoder.UavBarrier(&m_bufferHandle, 1);

        // ---- Transition back: UNORDERED_ACCESS → read state ----
        RhiResourceTransitionDesc toRead{};
        toRead.resource = m_bufferHandle;
        toRead.before = RhiResourceState::UnorderedAccess;
        toRead.after = kReadState;
        encoder.TransitionResources(&toRead, 1);

        m_emitCursor = (m_emitCursor + emitCount) % m_capacity;
        ++m_frameCounter;
        return true;
    }

} // namespace SasamiEngine::Renderer::Particles
