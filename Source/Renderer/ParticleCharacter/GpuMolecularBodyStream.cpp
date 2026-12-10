#include "Renderer/ParticleCharacter/GpuMolecularBodyStream.h"

#include "Renderer/Resources/ShaderCompilationService.h"
#include "Renderer/Structures/Vertex.h"
#include "Renderer/RHI/RhiBufferHelpers.h"

#include <string>
#include <vector>

namespace SasamiEngine::inline Renderer::ParticleCharacter
{
    namespace
    {
        using namespace RHI::RhiBufferHelpers;

        constexpr uint32_t GROUP_SIZE = 64;
        constexpr uint64_t PARAMS_STRIDE = 256;
        constexpr uint64_t EXPAND_PARAMS_OFFSET = 192;   // after the 192-byte step params
        static_assert(sizeof(MolecularStepParamsGpu) <= EXPAND_PARAMS_OFFSET, "step params overlap the expand params");
        constexpr uint64_t CHUNK_PARAMS_OFFSET = 224;    // after the 16-byte expand params
        static_assert(CHUNK_PARAMS_OFFSET + sizeof(MolecularChunkParamsGpu) <= PARAMS_STRIDE, "chunk params past the slot");
        constexpr uint32_t CHUNK_BINDING_COUNT = 6;      // t0 params, t1 starts, t2 members, t3 offsets, u0 particles, u1 rotations
        constexpr uint32_t VERTEX_STRIDE = sizeof(Vertex);
        constexpr uint32_t STEP_BINDING_COUNT = 9;   // 0 targets t0, 1 normals t1, 2 params t2, 3 particles u0, 4 oracle t3,
                                                     // 5-8 wind field t4-t7 (sdf, u, v, w)
        constexpr uint32_t EXPAND_BINDING_COUNT = 4; // 0 params t0, 1 colours t1, 2 particles u0, 3 vertices u1

        std::string MakeError(const char* message)
        {
            return std::string("GpuMolecularBodyStream: ") + message;
        }

        bool CreatePipeline(IRhiDevice& device, const wchar_t* file, const RhiBindingRangeDesc* bindings, uint32_t bindingCount,
                            RhiPipelineLayoutHandle& outLayout, RhiPipelineHandle& outPipeline, std::string& outError)
        {
            std::vector<uint8_t> bytecode;
            if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc("ParticleCharacter", file, "CSMain", "cs_6_0", bytecode)
                || bytecode.empty()) {
                outError = MakeError("failed to compile a compute shader");
                return false;
            }
            RhiShaderModuleDesc shaderDesc{};
            shaderDesc.bytecode = bytecode.data();
            shaderDesc.bytecodeSize = bytecode.size();
            shaderDesc.entryPoint = "CSMain";
            shaderDesc.stage = RhiShaderStageFlags::Compute;
            if (!device.CreateRhiShaderModule(shaderDesc).IsValid()) {
                outError = MakeError("failed to create a shader module");
                return false;
            }
            RhiPipelineLayoutDesc layoutDesc{};
            layoutDesc.bindings = bindings;
            layoutDesc.bindingCount = bindingCount;
            layoutDesc.allowInputAssembler = false;
            const RhiPipelineLayoutHandle layout = device.CreateRhiPipelineLayout(layoutDesc);
            if (!layout.IsValid()) {
                outError = MakeError("failed to create a pipeline layout");
                return false;
            }
            RhiComputePipelineDesc pipelineDesc{};
            pipelineDesc.layout = layout;
            pipelineDesc.shader = shaderDesc;
            const RhiPipelineHandle pipeline = device.CreateRhiComputePipeline(pipelineDesc);
            if (!pipeline.IsValid()) {
                outError = MakeError("failed to create a compute pipeline");
                return false;
            }
            outLayout = device.GetBindablePipelineLayoutHandle(layout);
            outPipeline = device.GetBindablePipelineHandle(pipeline);
            if (!outLayout.IsValid() || !outPipeline.IsValid()) {
                outError = MakeError("failed to resolve a bindable pipeline");
                return false;
            }
            return true;
        }

        RhiBindingRangeDesc InlineBinding(bool uav, uint32_t reg)
        {
            RhiBindingRangeDesc b{};
            b.type = uav ? RhiBindingType::UnorderedAccess : RhiBindingType::ShaderResource;
            b.visibility = RhiShaderStageFlags::Compute;
            b.baseRegister = reg;
            b.registerSpace = 0;
            b.descriptorCount = 1;
            b.inlineRootDescriptor = true;
            b.bufferResource = true;
            return b;
        }

        uint32_t GroupCount(uint32_t count)
        {
            return (count + GROUP_SIZE - 1) / GROUP_SIZE;
        }
    }

    GpuMolecularBodyStream::~GpuMolecularBodyStream()
    {
        Shutdown();
    }

    bool GpuMolecularBodyStream::Initialize(IRhiDevice& device, const std::vector<MolecularParticleGpu>& particles,
                                            const uint32_t* sampleColors, uint32_t vertexBufferVertices, std::string& outError)
    {
        Shutdown();
        if (device.GetRhiBackendApi() != RhiBackendApi::DirectX12) {
            outError = MakeError("only the D3D12 backend is supported");
            return false;
        }
        const uint32_t count = static_cast<uint32_t>(particles.size());
        if (count == 0) {
            outError = MakeError("no particles");
            return false;
        }
        if (vertexBufferVertices < static_cast<uint64_t>(count) * VERTICES_PER_PARTICLE) {
            outError = MakeError("vertex buffer smaller than count * 6");
            return false;
        }

        const RhiBindingRangeDesc stepBindings[STEP_BINDING_COUNT] = {
            InlineBinding(false, 0), InlineBinding(false, 1), InlineBinding(false, 2), InlineBinding(true, 0), InlineBinding(false, 3),
            InlineBinding(false, 4), InlineBinding(false, 5), InlineBinding(false, 6), InlineBinding(false, 7),
        };
        const RhiBindingRangeDesc expandBindings[EXPAND_BINDING_COUNT] = {
            InlineBinding(false, 0), InlineBinding(false, 1), InlineBinding(true, 0), InlineBinding(true, 1),
        };
        if (!CreatePipeline(device, L"Compute/ParticleCharacter/MolecularBodyStep_CS.hlsl", stepBindings, STEP_BINDING_COUNT,
                            m_stepLayout, m_stepPipeline, outError)
            || !CreatePipeline(device, L"Compute/ParticleCharacter/MolecularBodyExpand_CS.hlsl", expandBindings,
                               EXPAND_BINDING_COUNT, m_expandLayout, m_expandPipeline, outError)) {
            return false;
        }
        const RhiBindingRangeDesc chunkBindings[CHUNK_BINDING_COUNT] = {
            InlineBinding(false, 0), InlineBinding(false, 1), InlineBinding(false, 2), InlineBinding(false, 3),
            InlineBinding(true, 0), InlineBinding(true, 1),
        };
        if (!CreatePipeline(device, L"Compute/ParticleCharacter/MolecularBodyChunk_CS.hlsl", chunkBindings, CHUNK_BINDING_COUNT,
                            m_chunkLayout, m_chunkPipeline, outError)) {
            return false;
        }
        m_device = &device;
        m_count = count;

        const RhiBufferUsageFlags readOnly = RhiBufferUsageFlags::ShaderResource | RhiBufferUsageFlags::Structured;
        m_particles = device.CreateRhiBuffer(
            MakeBufferDesc(static_cast<uint64_t>(count) * sizeof(MolecularParticleGpu), sizeof(MolecularParticleGpu),
                           RhiBufferUsageFlags::UnorderedAccess | RhiBufferUsageFlags::CopySource | RhiBufferUsageFlags::Structured,
                           RhiMemoryUsage::GpuOnly, RhiResourceState::UnorderedAccess),
            particles.data());

        std::vector<uint32_t> white;
        if (sampleColors == nullptr) {
            white.assign(count, 0x00FFFFFFu);
            sampleColors = white.data();
        }
        m_colors = device.CreateRhiBuffer(
            MakeBufferDesc(static_cast<uint64_t>(count) * sizeof(uint32_t), sizeof(uint32_t), readOnly, RhiMemoryUsage::CpuToGpu,
                           RhiResourceState::ShaderResource),
            sampleColors);

        m_vertexBuffer = device.CreateRhiBuffer(
            MakeBufferDesc(static_cast<uint64_t>(vertexBufferVertices) * VERTEX_STRIDE, VERTEX_STRIDE,
                           RhiBufferUsageFlags::Vertex | RhiBufferUsageFlags::UnorderedAccess | RhiBufferUsageFlags::CopySource,
                           RhiMemoryUsage::GpuOnly, RhiResourceState::UnorderedAccess),
            nullptr);

        // D3D12_DRAW_INDEXED_ARGUMENTS, fixed: every particle's 24 indices, one instance. An upload heap
        // buffer stays in GENERIC_READ, which includes INDIRECT_ARGUMENT.
        const uint32_t args[8] = { count * INDICES_PER_PARTICLE, 1, 0, 0, 0, 0, 0, 0 };
        m_argsBuffer = device.CreateRhiBuffer(
            MakeBufferDesc(sizeof(args), 0, RhiBufferUsageFlags::ShaderResource, RhiMemoryUsage::CpuToGpu,
                           RhiResourceState::ShaderResource),
            args);

        m_poseRing = device.CreateRhiBuffer(
            MakeBufferDesc(static_cast<uint64_t>(RING_SIZE) * count * 6 * sizeof(float), sizeof(float), readOnly,
                           RhiMemoryUsage::CpuToGpu, RhiResourceState::ShaderResource),
            nullptr);
        m_paramsRing = device.CreateRhiBuffer(
            MakeBufferDesc(RING_SIZE * PARAMS_STRIDE, 16, readOnly, RhiMemoryUsage::CpuToGpu, RhiResourceState::ShaderResource),
            nullptr);

        m_chunkStarts = device.CreateRhiBuffer(
            MakeBufferDesc(static_cast<uint64_t>(count + 1) * sizeof(uint32_t), sizeof(uint32_t), readOnly,
                           RhiMemoryUsage::CpuToGpu, RhiResourceState::ShaderResource),
            nullptr);
        m_chunkMembers = device.CreateRhiBuffer(
            MakeBufferDesc(static_cast<uint64_t>(count) * sizeof(uint32_t), sizeof(uint32_t), readOnly,
                           RhiMemoryUsage::CpuToGpu, RhiResourceState::ShaderResource),
            nullptr);
        m_chunkOffsets = device.CreateRhiBuffer(
            MakeBufferDesc(static_cast<uint64_t>(count) * 3 * sizeof(float), sizeof(float), readOnly,
                           RhiMemoryUsage::CpuToGpu, RhiResourceState::ShaderResource),
            nullptr);
        m_chunkRotations = device.CreateRhiBuffer(
            MakeBufferDesc(static_cast<uint64_t>(count) * 4 * sizeof(float), 4 * sizeof(float),
                           RhiBufferUsageFlags::UnorderedAccess | RhiBufferUsageFlags::Structured, RhiMemoryUsage::GpuOnly,
                           RhiResourceState::UnorderedAccess),
            nullptr);

        bool readbackOk = m_chunkStarts.IsValid() && m_chunkMembers.IsValid() && m_chunkOffsets.IsValid()
                          && m_chunkRotations.IsValid();
        for (uint32_t i = 0; i < READBACK_SLOTS; ++i) {
            m_readback[i] = device.CreateRhiBuffer(
                MakeBufferDesc(static_cast<uint64_t>(count) * sizeof(MolecularParticleGpu), 0, RhiBufferUsageFlags::CopyDest,
                               RhiMemoryUsage::GpuToCpu, RhiResourceState::CopyDest),
                nullptr);
            readbackOk = readbackOk && m_readback[i].IsValid();
            m_readbackSequenceOf[i] = NO_READBACK;
            m_readbackStepOf[i] = 0;
        }

        if (!readbackOk || !m_particles.IsValid() || !m_colors.IsValid() || !m_vertexBuffer.IsValid() || !m_argsBuffer.IsValid()
            || !m_poseRing.IsValid() || !m_paramsRing.IsValid()) {
            outError = MakeError("failed to create the buffers");
            Shutdown();
            return false;
        }
        if (device.GetRhiBufferGpuAddress(m_particles) == 0 || device.GetRhiBufferGpuAddress(m_colors) == 0
            || device.GetRhiBufferGpuAddress(m_vertexBuffer) == 0 || device.GetRhiBufferGpuAddress(m_poseRing) == 0
            || device.GetRhiBufferGpuAddress(m_paramsRing) == 0) {
            outError = MakeError("a buffer has no GPU address");
            Shutdown();
            return false;
        }
        m_cursor = 0;
        m_pendingSlot = UINT32_MAX;
        m_inDrawState = false;
        m_recordedSteps = 0;
        m_droppedSteps = 0;
        m_nextReadbackSequence = 0;
        m_pendingReadback = NO_READBACK;
        m_lastReadSequence = NO_READBACK;
        m_readbackReads = 0;
        m_chunkClusters = 0;
        m_chunkResetPending = false;
        m_pendingChunked = false;
        return true;
    }

    void GpuMolecularBodyStream::Shutdown()
    {
        if (m_device != nullptr) {
            for (RhiBufferHandle* buffer : { &m_particles, &m_colors, &m_vertexBuffer, &m_argsBuffer, &m_poseRing, &m_paramsRing,
                                             &m_chunkStarts, &m_chunkMembers, &m_chunkOffsets, &m_chunkRotations }) {
                if (buffer->IsValid()) {
                    m_device->DestroyRhiResource(*buffer);
                }
                *buffer = {};
            }
            for (RhiBufferHandle& buffer : m_readback) {
                if (buffer.IsValid()) {
                    m_device->DestroyRhiResource(buffer);
                }
                buffer = {};
            }
        }
        m_pendingReadback = NO_READBACK;
        m_stepLayout = {};
        m_stepPipeline = {};
        m_expandLayout = {};
        m_expandPipeline = {};
        m_chunkLayout = {};
        m_chunkPipeline = {};
        m_chunkClusters = 0;
        m_pendingChunked = false;
        m_count = 0;
        m_cursor = 0;
        m_pendingSlot = UINT32_MAX;
        m_inDrawState = false;
        m_device = nullptr;
    }

    bool GpuMolecularBodyStream::QueueStep(const float* targets, const float* normals, const MolecularStepParamsGpu& params,
                                           const MolecularExpandParamsGpu& expand, std::string& outError,
                                           float chunkStiffness)
    {
        if (m_device == nullptr) {
            outError = MakeError("not initialized");
            return false;
        }
        if (targets == nullptr || normals == nullptr || params.count != m_count || expand.count != m_count) {
            outError = MakeError("bad step inputs");
            return false;
        }
        uint32_t slot = m_pendingSlot;
        if (slot != UINT32_MAX) {
            ++m_droppedSteps;   // not recorded yet: overwrite the same slot
        } else {
            slot = m_cursor;
            m_cursor = (m_cursor + 1) % RING_SIZE;
        }
        const uint64_t poseFloats = static_cast<uint64_t>(m_count) * 3;
        const uint64_t poseOffset = static_cast<uint64_t>(slot) * poseFloats * 2 * sizeof(float);
        if (!m_device->UpdateRhiBuffer(m_poseRing, poseOffset, targets, poseFloats * sizeof(float))
            || !m_device->UpdateRhiBuffer(m_poseRing, poseOffset + poseFloats * sizeof(float), normals, poseFloats * sizeof(float))
            || !m_device->UpdateRhiBuffer(m_paramsRing, slot * PARAMS_STRIDE, &params, sizeof(params))
            || !m_device->UpdateRhiBuffer(m_paramsRing, slot * PARAMS_STRIDE + EXPAND_PARAMS_OFFSET, &expand, sizeof(expand))) {
            outError = MakeError("failed to update the rings");
            return false;
        }
        m_pendingChunked = chunkStiffness > 0.0f && m_chunkClusters > 0;
        if (m_pendingChunked) {
            MolecularChunkParamsGpu chunk{};
            chunk.clusterCount = m_chunkClusters;
            chunk.stiffness = chunkStiffness;
            chunk.dt = params.dt;
            chunk.resetRotation = m_chunkResetPending ? 1u : 0u;   // re-read when a replaced step is queued again
            if (!m_device->UpdateRhiBuffer(m_paramsRing, slot * PARAMS_STRIDE + CHUNK_PARAMS_OFFSET, &chunk, sizeof(chunk))) {
                outError = MakeError("failed to update the chunk params");
                return false;
            }
        }
        m_pendingSlot = slot;
        return true;
    }

    void GpuMolecularBodyStream::SetWindField(const RhiGpuAddress* addresses)
    {
        for (uint32_t f = 0; f < 4; ++f) {
            m_fieldAddress[f] = addresses != nullptr ? addresses[f] : 0;
        }
    }

    bool GpuMolecularBodyStream::SetChunks(const ShapeMatchingClusters& clusters, std::string& outError)
    {
        if (m_device == nullptr) {
            outError = MakeError("not initialized");
            return false;
        }
        const std::vector<uint32_t>& starts = clusters.ClusterStarts();
        const std::vector<uint32_t>& members = clusters.Members();
        const std::vector<float>& offsets = clusters.RestOffsets();
        if (members.size() > m_count || starts.size() > static_cast<size_t>(m_count) + 1 || offsets.size() != members.size() * 3) {
            outError = MakeError("clustering does not fit the particle count");
            return false;
        }
        // Earlier frames may still run the chunk pass on the old clustering.
        m_device->WaitForRhiIdle();
        m_chunkClusters = 0;
        if (!starts.empty()
            && (!m_device->UpdateRhiBuffer(m_chunkStarts, 0, starts.data(), starts.size() * sizeof(uint32_t))
                || (!members.empty() && !m_device->UpdateRhiBuffer(m_chunkMembers, 0, members.data(), members.size() * sizeof(uint32_t)))
                || (!offsets.empty() && !m_device->UpdateRhiBuffer(m_chunkOffsets, 0, offsets.data(), offsets.size() * sizeof(float))))) {
            outError = MakeError("failed to upload the clusters");
            return false;
        }
        m_chunkClusters = clusters.ClusterCount();
        m_chunkResetPending = true;
        return true;
    }

    uint64_t GpuMolecularBodyStream::RequestReadback()
    {
        if (m_device == nullptr || m_pendingSlot == UINT32_MAX) {
            return NO_READBACK;
        }
        if (m_pendingReadback == NO_READBACK) {
            m_pendingReadback = m_nextReadbackSequence++;
        }
        return m_pendingReadback;
    }

    bool GpuMolecularBodyStream::ReadLatest(std::vector<MolecularParticleGpu>& outParticles, uint64_t& outSequence)
    {
        if (m_device == nullptr) {
            return false;
        }
        uint32_t best = UINT32_MAX;
        for (uint32_t i = 0; i < READBACK_SLOTS; ++i) {
            const uint64_t sequence = m_readbackSequenceOf[i];
            if (sequence == NO_READBACK || m_readbackStepOf[i] + READ_LAG > m_recordedSteps
                || (m_lastReadSequence != NO_READBACK && sequence <= m_lastReadSequence)) {
                continue;
            }
            if (best == UINT32_MAX || sequence > m_readbackSequenceOf[best]) {
                best = i;
            }
        }
        if (best == UINT32_MAX) {
            return false;
        }
        outParticles.resize(m_count);
        if (!m_device->ReadRhiBuffer(m_readback[best], 0, outParticles.data(),
                                     static_cast<uint64_t>(m_count) * sizeof(MolecularParticleGpu))) {
            return false;
        }
        outSequence = m_readbackSequenceOf[best];
        m_lastReadSequence = outSequence;
        ++m_readbackReads;
        return true;
    }

    void GpuMolecularBodyStream::Record(IRhiCommandEncoder& encoder)
    {
        if (m_device == nullptr || m_pendingSlot == UINT32_MAX) {
            return;
        }
        const uint32_t slot = m_pendingSlot;
        const uint64_t poseBytes = static_cast<uint64_t>(m_count) * 3 * sizeof(float);
        const RhiGpuAddress targets = m_device->GetRhiBufferGpuAddress(m_poseRing) + static_cast<uint64_t>(slot) * poseBytes * 2;
        const RhiGpuAddress normals = targets + poseBytes;
        const RhiGpuAddress params = m_device->GetRhiBufferGpuAddress(m_paramsRing) + slot * PARAMS_STRIDE;
        const RhiGpuAddress particles = m_device->GetRhiBufferGpuAddress(m_particles);
        const RhiGpuAddress vertices = m_device->GetRhiBufferGpuAddress(m_vertexBuffer);
        const RhiGpuAddress colors = m_device->GetRhiBufferGpuAddress(m_colors);

        encoder.BeginDebugLabel("MolecularBodyStream");
        if (m_inDrawState) {
            RhiResourceTransitionDesc toUav{};
            toUav.resource = m_vertexBuffer;
            toUav.before = RhiResourceState::VertexBuffer;
            toUav.after = RhiResourceState::UnorderedAccess;
            encoder.TransitionResources(&toUav, 1);
            m_inDrawState = false;
        }

        RhiDispatchDesc dispatch{};
        dispatch.groupCountX = GroupCount(m_count);
        dispatch.groupCountY = 1;
        dispatch.groupCountZ = 1;

        encoder.SetComputePipelineLayout(m_stepLayout);
        encoder.SetComputePipeline(m_stepPipeline);
        encoder.SetComputeShaderResourceView(0, targets);
        encoder.SetComputeShaderResourceView(1, normals);
        encoder.SetComputeShaderResourceView(2, params);
        encoder.SetComputeUnorderedAccessView(3, particles);
        encoder.SetComputeShaderResourceView(4, targets);   // oracle slot, never read (useOracle 0)
        for (uint32_t f = 0; f < 4; ++f) {
            // The field (params.useField 1), else a dummy that is never read: t4-t7 must always be bound.
            encoder.SetComputeShaderResourceView(5 + f, m_fieldAddress[f] != 0 ? m_fieldAddress[f] : targets);
        }
        encoder.Dispatch(dispatch);
        encoder.UavBarrier(&m_particles, 1);

        if (m_pendingChunked) {
            const RhiBufferHandle rotations = m_chunkRotations;
            encoder.SetComputePipelineLayout(m_chunkLayout);
            encoder.SetComputePipeline(m_chunkPipeline);
            encoder.SetComputeShaderResourceView(0, params + CHUNK_PARAMS_OFFSET);
            encoder.SetComputeShaderResourceView(1, m_device->GetRhiBufferGpuAddress(m_chunkStarts));
            encoder.SetComputeShaderResourceView(2, m_device->GetRhiBufferGpuAddress(m_chunkMembers));
            encoder.SetComputeShaderResourceView(3, m_device->GetRhiBufferGpuAddress(m_chunkOffsets));
            encoder.SetComputeUnorderedAccessView(4, particles);
            encoder.SetComputeUnorderedAccessView(5, m_device->GetRhiBufferGpuAddress(rotations));
            RhiDispatchDesc chunkDispatch{};
            chunkDispatch.groupCountX = GroupCount(m_chunkClusters);
            chunkDispatch.groupCountY = 1;
            chunkDispatch.groupCountZ = 1;
            encoder.Dispatch(chunkDispatch);
            const RhiBufferHandle written[2] = { m_particles, rotations };
            encoder.UavBarrier(written, 2);
            m_chunkResetPending = false;
        }

        encoder.SetComputePipelineLayout(m_expandLayout);
        encoder.SetComputePipeline(m_expandPipeline);
        encoder.SetComputeShaderResourceView(0, params + EXPAND_PARAMS_OFFSET);
        encoder.SetComputeShaderResourceView(1, colors);
        encoder.SetComputeUnorderedAccessView(2, particles);
        encoder.SetComputeUnorderedAccessView(3, vertices);
        encoder.Dispatch(dispatch);
        encoder.UavBarrier(&m_vertexBuffer, 1);

        if (m_pendingReadback != NO_READBACK) {
            const uint32_t readbackSlot = static_cast<uint32_t>(m_pendingReadback % READBACK_SLOTS);
            RhiResourceTransitionDesc toCopy{};
            toCopy.resource = m_particles;
            toCopy.before = RhiResourceState::UnorderedAccess;
            toCopy.after = RhiResourceState::CopySource;
            encoder.TransitionResources(&toCopy, 1);
            RhiBufferCopyDesc copy{};
            copy.source = m_particles;
            copy.destination = m_readback[readbackSlot];
            copy.sizeInBytes = static_cast<uint64_t>(m_count) * sizeof(MolecularParticleGpu);
            encoder.CopyBuffer(copy);
            RhiResourceTransitionDesc back = toCopy;
            back.before = RhiResourceState::CopySource;
            back.after = RhiResourceState::UnorderedAccess;
            encoder.TransitionResources(&back, 1);
            m_readbackSequenceOf[readbackSlot] = m_pendingReadback;
            m_readbackStepOf[readbackSlot] = m_recordedSteps;
            m_pendingReadback = NO_READBACK;
        }

        RhiResourceTransitionDesc toDraw{};
        toDraw.resource = m_vertexBuffer;
        toDraw.before = RhiResourceState::UnorderedAccess;
        toDraw.after = RhiResourceState::VertexBuffer;
        encoder.TransitionResources(&toDraw, 1);
        m_inDrawState = true;
        encoder.EndDebugLabel();

        m_pendingSlot = UINT32_MAX;
        m_pendingChunked = false;
        ++m_recordedSteps;
    }
}
