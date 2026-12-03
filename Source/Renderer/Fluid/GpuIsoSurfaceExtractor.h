#pragma once

#include "Renderer/RHI/RhiDevice.h"
#include "Renderer/Structures/Vertex.h"

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::Renderer::Fluid
{
    // One density field on the GPU, laid out like SmokeVolumeSim's state buffer.
    struct GpuIsoSurfaceInputs
    {
        // StructuredBuffer<float4> (xyz = velocity, w = density), cell (x, y, z) at x + y*dims[0] + z*dims[0]*dims[1],
        // sample at origin + (i + 0.5) * cellSize. Read as a root SRV; it must be in a non-pixel shader resource
        // state (SmokeVolumeSim keeps it in NON_PIXEL_SHADER_RESOURCE between its passes).
        RhiGpuAddress densityState = 0;
        uint32_t dims[3] = { 0, 0, 0 };
        float origin[3] = { 0.0f, 0.0f, 0.0f };
        float cellSize = 1.0f;
        float iso = 0.5f;   // must be > 0: samples outside the grid read 0, which closes the surface at the border
    };

    // Marching tetrahedra on the GPU (TODO 3b-7): the same polygonisation as the CPU ExtractIsoSurface
    // (MarchingTetrahedra.cpp: Kuhn split into 6 tetrahedra, edge vertices by linear interpolation, normals from
    // the interpolated central-difference gradient, triangles wound counter-clockwise seen from outside), written
    // straight into a vertex buffer that a static mesh draws with DrawIndexedIndirect (MeshBuffer::SetGpuGeometry).
    // Shaders/Compute/Fluid/IsoSurfaceMT_CS.hlsl: ResetMain (1 thread) zeroes the counter, ExtractMain (one thread per
    // cell of the padded lattice, cells -1..dims-1 per axis) appends each triangle's 3 unshared vertices at
    // InterlockedAdd(counter, 1) * 3 and drops those past the capacity (the counter keeps counting, so
    // requested - written = dropped), FinalizeMain (1 thread) writes {min(counter, max) * 3, 1, 0, 0, 0}.
    // Vertices are unshared and their order changes from run to run (atomic append); colour is white, uv 0.
    // The approach is the atomic-append variant of GPU iso-surface extraction; Dyken et al. 2008 (HistoPyramids)
    // give a deterministic compaction, not needed for opaque drawing.
    // Args buffer layout (raw, 32 bytes): [0, 20) D3D12_DRAW_INDEXED_ARGUMENTS, [20, 24) the raw triangle counter.
    // Resource states: both buffers rest in UnorderedAccess before the first Record. Record leaves the vertex buffer
    // in VertexBuffer and the args in IndirectArgument, and moves them back to UnorderedAccess at its own start.
    // DX12 only (root descriptors by GPU address, ExecuteIndirect); Initialize fails on other backends.
    class GpuIsoSurfaceExtractor
    {
    public:
        static constexpr uint32_t kArgsBufferBytes = 32;
        static constexpr uint32_t kCounterOffsetBytes = 20;
        static constexpr uint32_t kParamsRingSize = 8;    // assumes < 8 frames in flight, like CrowdGpuCuller
        static constexpr uint32_t kParamsStrideBytes = 256;

        ~GpuIsoSurfaceExtractor();

        // maxTriangles: capacity of the append. vertexBufferVertices: size of the vertex buffer in vertices,
        // >= maxTriangles * 3; pass the vertex count of the static mesh it replaces (that mesh binds the buffer
        // with its uploaded size, e.g. IsoSurfaceDynamicMesh's 3 * capacity + 2).
        bool Initialize(IRhiDevice& device, uint32_t maxTriangles, uint32_t vertexBufferVertices, std::string& outError);
        bool IsInitialized() const { return m_device != nullptr; }
        void Shutdown();

        // The frame records only while enabled (Renderer checks this). iso goes into the next Record.
        void SetEnabled(bool enabled) { m_enabled = enabled; }
        bool IsEnabled() const { return m_enabled; }
        void SetIso(float iso) { m_iso = iso; }
        float GetIso() const { return m_iso; }

        // Records reset + extract + finalize into `encoder` (no submit). inputs.iso is ignored; GetIso() is used.
        // Fails without recording on empty dims, a zero address or iso <= 0.
        bool Record(IRhiCommandEncoder& encoder, const GpuIsoSurfaceInputs& inputs, std::string& outError);
        // Debug: records the same into its own encoder, submits and waits for the GPU (blocking).
        bool ExtractNow(const GpuIsoSurfaceInputs& inputs, std::string& outError);

        // Debug, blocking: waits for the GPU and reads the counter back. written <= MaxTriangles();
        // requested is what the shader tried to append (requested - written were dropped).
        bool ReadCounts(uint32_t& outWritten, uint32_t& outRequested, std::string& outError);
        // Debug, blocking: copies the first `triangles` * 3 vertices back.
        bool ReadVertices(uint32_t triangles, std::vector<Vertex>& outVertices, std::string& outError);

        RhiBufferHandle VertexBuffer() const { return m_vertexBuffer; }
        RhiBufferHandle ArgsBuffer() const { return m_argsBuffer; }
        uint32_t MaxTriangles() const { return m_maxTriangles; }
        uint64_t RecordCount() const { return m_recordCount; }

    private:
        IRhiDevice* m_device = nullptr;
        RhiPipelineLayoutHandle m_layout{};          // bindable
        RhiPipelineHandle m_resetPipeline{};         // bindable
        RhiPipelineHandle m_extractPipeline{};       // bindable
        RhiPipelineHandle m_finalizePipeline{};      // bindable
        RhiBufferHandle m_vertexBuffer{};            // GpuOnly, Vertex | UnorderedAccess, vertexBufferVertices * 48 B
        RhiGpuAddress m_vertexAddress = 0;
        RhiBufferHandle m_argsBuffer{};              // GpuOnly, kArgsBufferBytes, raw
        RhiGpuAddress m_argsAddress = 0;
        RhiBufferHandle m_paramsRing{};              // CpuToGpu, kParamsRingSize * kParamsStrideBytes
        RhiGpuAddress m_paramsRingAddress = 0;
        uint32_t m_paramsRingCursor = 0;
        uint32_t m_maxTriangles = 0;
        uint32_t m_vertexBufferVertices = 0;
        bool m_inDrawState = false;                  // Record left the buffers in VertexBuffer / IndirectArgument
        bool m_enabled = false;
        float m_iso = 0.5f;
        uint64_t m_recordCount = 0;
    };
}

namespace SasamiEngine { using namespace Renderer; }
