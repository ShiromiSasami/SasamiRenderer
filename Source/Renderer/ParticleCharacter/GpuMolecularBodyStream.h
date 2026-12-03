#pragma once

#include "Renderer/ParticleCharacter/GpuMolecularBodyStepper.h"
#include "Renderer/ParticleCharacter/ShapeMatchingClusters.h"
#include "Renderer/RHI/RhiDevice.h"

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::Renderer::ParticleCharacter
{
    // The HLSL ExpandParams of MolecularBodyExpand_CS.hlsl (16 bytes).
    struct MolecularExpandParamsGpu
    {
        uint32_t count;
        float radius;                // octahedron radius (world units)
        uint32_t textureColor;       // 1: per-particle sample colour, free particles drift half-way to blue
        uint32_t pad;
    };
    static_assert(sizeof(MolecularExpandParamsGpu) == 16, "MolecularExpandParamsGpu must match the HLSL ExpandParams layout");

    // The HLSL ChunkParams of MolecularBodyChunk_CS.hlsl (32 bytes). Filled by GpuMolecularBodyStream.
    struct MolecularChunkParamsGpu
    {
        uint32_t clusterCount;
        float stiffness;
        float dt;
        uint32_t resetRotation;
        uint32_t pad[4];
    };
    static_assert(sizeof(MolecularChunkParamsGpu) == 32, "MolecularChunkParamsGpu must match the HLSL ChunkParams layout");

    // Particle character stage 2b-2: the molecular body lives on the GPU and is drawn from there.
    // The particle buffer stays resident (GpuOnly, UnorderedAccess). Each frame the CPU queues one
    // step (targets / normals of the current pose and the step params, written into an upload ring of
    // RING_SIZE slots, which assumes fewer than RING_SIZE frames in flight, like GpuIsoSurfaceExtractor),
    // and Record (called from the frame compute hook, so it lands in the frame's own command list)
    // dispatches MolecularBodyStep_CS on it, then MolecularBodyExpand_CS writes 6 octahedron vertices
    // per particle (the ParticleCharacterSceneMesh layout: same directions, clockwise faces, colour =
    // linear bond / texture colour) into a vertex buffer that a static mesh draws with
    // DrawIndexedIndirect (Renderer::SetStaticMeshGpuGeometry). The args are fixed
    // ({count * 24, 1, 0, 0, 0}) and live in an upload heap buffer (GENERIC_READ covers
    // INDIRECT_ARGUMENT). Positions reach the CPU only through RequestReadback (stage 2b-3 c): the
    // particle buffer of that step is copied into one of READBACK_SLOTS readback buffers and
    // ReadLatest returns it once READ_LAG more steps were recorded (assumed finished by then, like
    // GpuWindParticleStream; not checked with a fence).
    // Not bit-identical to the CPU MolecularBody (exp / division ulp, TODO 2a-2). Wind uses one
    // uniform air velocity (no field samples). Shape-matching chunks run as
    // MolecularBodyChunk_CS after the step (SetChunks, 2b-3b). DX12 only (DXIL, root descriptors).
    class GpuMolecularBodyStream
    {
    public:
        static constexpr uint32_t RING_SIZE = 8;
        static constexpr uint32_t VERTICES_PER_PARTICLE = 6;
        static constexpr uint32_t INDICES_PER_PARTICLE = 24;
        static constexpr uint32_t READBACK_SLOTS = 4;
        static constexpr uint32_t READ_LAG = 3;
        static constexpr uint64_t NO_READBACK = UINT64_MAX;

        ~GpuMolecularBodyStream();

        // particles: initial state (count = particles.size()). sampleColors: count IM_COL32-packed sRGB
        // (r | g<<8 | b<<16), or nullptr = white. vertexBufferVertices: vertex count of the static mesh
        // the vertex buffer replaces (>= count * 6; ParticleCharacterSceneMesh holds count * 6 + 2).
        bool Initialize(IRhiDevice& device, const std::vector<MolecularParticleGpu>& particles,
                        const uint32_t* sampleColors, uint32_t vertexBufferVertices, std::string& outError);
        void Shutdown();   // destroys at once: wait for the GPU first (DX12 frees immediately)
        bool IsInitialized() const { return m_device != nullptr; }

        // Main thread, once per frame: copies targets / normals (Count() * 3 floats each) and the params
        // (params.count must equal Count()) into the next ring slot for the next Record. Queuing again
        // before a Record replaces the pending step, which is then lost (DroppedSteps()).
        bool QueueStep(const float* targets, const float* normals, const MolecularStepParamsGpu& params,
                       const MolecularExpandParamsGpu& expand, std::string& outError, float chunkStiffness = 0.0f);
        // After a successful QueueStep: copy the particles of the pending step to the CPU. Returns the
        // readback sequence number (the same one when that step already has a readback), or NO_READBACK
        // when no step is pending. Request at most one per READ_LAG steps on average, or a slot can be
        // rewritten before it is read.
        uint64_t RequestReadback();
        // Newest readback that is READ_LAG steps old and not returned before; false when there is none.
        bool ReadLatest(std::vector<MolecularParticleGpu>& outParticles, uint64_t& outSequence);

        // Wind field buffers (0 sdf, 1 u, 2 v, 3 w; Voxel::GpuWindFieldBuffers) the next Records bind at
        // t4-t7, or nullptr for none. QueueStep's params.useField must be 0 without a field. The caller
        // keeps the buffers alive until the GPU is past the last Record that used them.
        void SetWindField(const RhiGpuAddress* addresses);

        // Chunks (stage 2b-3b): uploads a captured clustering (ShapeMatchingClusters over Count() particles)
        // for MolecularBodyChunk_CS, which then runs after every step whose QueueStep passed chunkStiffness > 0.
        // Waits for the GPU first (the cluster buffers are rewritten in place). The rotations restart from
        // identity on the next chunked step.
        bool SetChunks(const ShapeMatchingClusters& clusters, std::string& outError);
        uint32_t ChunkClusters() const { return m_chunkClusters; }

        // Frame compute hook: records the pending step + expansion, nothing when none is pending.
        // The vertex buffer is in VertexBuffer state between Records.
        void Record(IRhiCommandEncoder& encoder);

        RhiBufferHandle VertexBuffer() const { return m_vertexBuffer; }
        RhiBufferHandle ArgsBuffer() const { return m_argsBuffer; }
        uint32_t Count() const { return m_count; }
        uint64_t RecordedSteps() const { return m_recordedSteps; }
        uint64_t DroppedSteps() const { return m_droppedSteps; }
        uint64_t ReadbackCount() const { return m_readbackReads; }

    private:
        IRhiDevice* m_device = nullptr;
        RhiPipelineLayoutHandle m_stepLayout{};     // bindable; as GpuMolecularBodyStepper: t0 t1 t2 u0 t3
        RhiPipelineHandle m_stepPipeline{};         // bindable
        RhiPipelineLayoutHandle m_expandLayout{};   // bindable; t0 params, t1 colours, u0 particles, u1 vertices
        RhiPipelineHandle m_expandPipeline{};       // bindable
        RhiBufferHandle m_particles{};              // GpuOnly, count * 48 B, UnorderedAccess
        RhiBufferHandle m_colors{};                 // CpuToGpu, count uint
        RhiBufferHandle m_vertexBuffer{};           // GpuOnly, Vertex | UnorderedAccess, vertexBufferVertices * 48 B
        RhiBufferHandle m_argsBuffer{};             // CpuToGpu, 20 B D3D12_DRAW_INDEXED_ARGUMENTS
        RhiBufferHandle m_poseRing{};               // CpuToGpu, RING_SIZE * count * 6 floats (targets then normals)
        RhiBufferHandle m_paramsRing{};             // CpuToGpu, RING_SIZE * PARAMS_STRIDE (step params, expand params at +128)
        uint32_t m_count = 0;
        uint32_t m_cursor = 0;                      // slot the next QueueStep writes
        uint32_t m_pendingSlot = UINT32_MAX;
        bool m_inDrawState = false;                 // vertex buffer in VertexBuffer (else UnorderedAccess)
        uint64_t m_recordedSteps = 0;
        uint64_t m_droppedSteps = 0;
        RhiBufferHandle m_readback[READBACK_SLOTS]{};   // GpuToCpu, count * 48 B, CopyDest
        uint64_t m_readbackSequenceOf[READBACK_SLOTS]{};  // sequence held by the slot, NO_READBACK = none
        uint64_t m_readbackStepOf[READBACK_SLOTS]{};      // RecordedSteps() index of the step copied there
        uint64_t m_nextReadbackSequence = 0;
        uint64_t m_pendingReadback = NO_READBACK;
        uint64_t m_lastReadSequence = NO_READBACK;
        uint64_t m_readbackReads = 0;
        RhiGpuAddress m_fieldAddress[4]{};
        RhiPipelineLayoutHandle m_chunkLayout{};    // bindable; t0 params, t1 starts, t2 members, t3 offsets, u0 particles, u1 rotations
        RhiPipelineHandle m_chunkPipeline{};        // bindable
        RhiBufferHandle m_chunkStarts{};            // CpuToGpu, (count + 1) uint
        RhiBufferHandle m_chunkMembers{};           // CpuToGpu, count uint
        RhiBufferHandle m_chunkOffsets{};           // CpuToGpu, count * 3 floats
        RhiBufferHandle m_chunkRotations{};         // GpuOnly, count float4 (clusters <= count), UnorderedAccess
        uint32_t m_chunkClusters = 0;
        bool m_chunkResetPending = false;
        bool m_pendingChunked = false;
    };
}

namespace SasamiEngine { using namespace Renderer; }
