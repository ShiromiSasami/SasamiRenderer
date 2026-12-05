#pragma once
#include <unordered_map>
#include <vector>

#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/RHI/RhiDevice.h"
#include "Renderer/Scene/DeferredUploadSink.h"
#include "Renderer/Scene/DynamicVertexRing.h"
#include "Renderer/Structures/Mesh.h"

namespace SasamiEngine::Renderer::Scene
{
    // Owns GPU-side buffers for a list of Meshes
    class MeshBuffer
    {
    public:
        struct GPUItem {
            Resource vb;
            Resource ib;
            RhiBufferHandle rhiVb{};
            RhiBufferHandle rhiIb{};
            VertexBufferView vbv{};
            IndexBufferView  ibv{};
            UINT vertexCount = 0;
            UINT indexCount = 0;
            // Set by SetGpuGeometry: vertex-path draws issue DrawIndexedIndirect from this buffer (one
            // D3D12_DRAW_INDEXED_ARGUMENTS at offset 0, in IndirectArgument state) instead of DrawIndexed.
            RhiBufferHandle indirectArgs{};
        };

        ~MeshBuffer();

        // cpuWritableVertices (lock-step with meshes, may be null): non-zero entries keep a CpuToGpu vertex
        // buffer whatever SetBufferMemory chose (SceneSubmitter passes RenderProxy::dynamicVertices).
        bool Upload(GraphicsDevice& device, const std::vector<Mesh>& meshes,
                    const DeferredUploadSink* sink = nullptr,
                    const std::vector<uint8_t>* cpuWritableVertices = nullptr);
        void Release();

        const std::vector<GPUItem>& Items() const { return m_items; }

        void Bind(IRhiCommandEncoder* enc, size_t i);

        // Toon outline normals (OutlineNormalBuilder), vertex stream 1 of the outline PSO. Built from the
        // same meshes as the last Upload; Upload and Release drop them. Once they were uploaded, Bind() fills slot 1: with the
        // mesh's outline normals when it has them and they are enabled, else with the NORMAL field of its
        // own vertex buffer (offset 12, stride 48), so an outline without them is the old one. Dynamic-vertex
        // and GPU-geometry meshes always take the fallback (their positions move, baked normals would not).
        bool UploadOutlineNormals(GraphicsDevice& device, const std::vector<Mesh>& meshes);
        void SetOutlineNormalsEnabled(bool enabled) { m_outlineNormalsEnabled = enabled; }
        bool GetOutlineNormalsEnabled() const { return m_outlineNormalsEnabled; }
        size_t OutlineNormalMeshCount() const;

        // GPU virtual address of mesh i's vertex buffer for root-descriptor SRV binding (the
        // virtual-geometry mesh shader reads vertices as a StructuredBuffer). Resolves the RHI
        // handle first and falls back to the legacy view; 0 when the mesh has no vertex buffer.
        D3D12_GPU_VIRTUAL_ADDRESS GetVertexBufferGpuVA(size_t i) const;
        // Same for the (R32) index buffer, read by the mesh-shader Phong tessellation (render.tessellation 2).
        D3D12_GPU_VIRTUAL_ADDRESS GetIndexBufferGpuVA(size_t i) const;

        // Draws only the first `count` indices of mesh i from now on (every vertex-path draw reads
        // GPUItem::indexCount). For a fixed-capacity mesh whose tail is unused; the next Upload restores the
        // full count. False when mesh i has no index buffer or `count` is 0 or past the uploaded indices.
        bool SetDrawIndexCount(size_t i, UINT count);

        // Writes vertices [first, first + count) of mesh i through a DynamicVertexRing of `slotCount` copies and
        // points the item's rhiVb at the copy just written, so every draw path follows it. The ring is created
        // on the first call from `vertices`, the full array (vertexCount must equal the uploaded count), which
        // must hold all of the mesh's current vertices. `frame` identifies the rendered frame (see
        // DynamicVertexRing::Write). The uploaded buffer stays allocated but unused until the next Upload / Release.
        bool WriteDynamicVertices(size_t i, const Vertex* vertices, size_t vertexCount, size_t first, size_t count,
                                  uint32_t slotCount, uint64_t frame, size_t* writtenVertices = nullptr);
        // True once WriteDynamicVertices has given mesh i a ring: its rhiVb then changes from frame to frame.
        bool HasDynamicVertices(size_t i) const { return m_dynamicVertices.count(i) != 0; }
        // Heap of the vertex / index buffers the next Upload creates (2b-3d A/B, `render.meshheap`).
        // The member default is CpuToGpu (native backends keep it); the DX12 frame path sets GpuOnly at init
        // (todo005, Shadow ~-1.1 ms in 2b-3d). GpuOnly makes UpdateRhiBuffer-based vertex edits
        // (Renderer::UpdateStaticMeshVertices) fail except on meshes Upload was told to keep CpuToGpu.
        void SetBufferMemory(RhiMemoryUsage memory) { m_bufferMemory = memory; }
        RhiMemoryUsage GetBufferMemory() const { return m_bufferMemory; }
        // Rings created from now on (WriteDynamicVertices) use DynamicVertexRing's gpuCopy mode; then
        // RecordDynamicVertexCopies must run on each frame's command list before the first draw.
        void SetDynamicVertexGpuCopy(bool enabled) { m_dynamicVertexGpuCopy = enabled; }
        bool GetDynamicVertexGpuCopy() const { return m_dynamicVertexGpuCopy; }
        void RecordDynamicVertexCopies(IRhiCommandEncoder& encoder);
        // False when mesh i's current vertex buffer cannot be written in place (GpuOnly, or a ring / GPU
        // geometry replaced it).
        bool IsVertexBufferCpuWritable(size_t i) const;

        // Points mesh i at geometry a compute shader writes: draws bind `vertexBuffer` (it must hold at least the
        // uploaded vertex count, same Vertex layout; the stride and size of the binding stay the uploaded ones)
        // and take their index count from `indirectArgs` (see GPUItem::indirectArgs). It takes precedence over a
        // DynamicVertexRing: while it is set, WriteDynamicVertices on mesh i returns false. The vertex buffer the item
        // had before (uploaded or ring copy) is put back by ClearGpuGeometry; Upload and Release drop the override.
        // False when mesh i has no index buffer or a handle is invalid. Calling it again replaces the buffers.
        bool SetGpuGeometry(size_t i, RhiBufferHandle vertexBuffer, RhiBufferHandle indirectArgs);
        void ClearGpuGeometry(size_t i);
        bool HasGpuGeometry(size_t i) const { return m_gpuGeometryPreviousVb.count(i) != 0; }

    private:
        struct DynamicVertices
        {
            RhiBufferHandle uploadedVb{};   // the item's own buffer, restored before Release destroys it
            DynamicVertexRing ring;
        };

        void ReleaseDynamicVertices();

        void ReleaseOutlineNormals();
        void BindOutlineStream(IRhiCommandEncoder* enc, size_t i) const;

        GraphicsDevice* m_device = nullptr;
        std::vector<GPUItem> m_items;
        std::vector<RhiBufferHandle> m_outlineNormals;   // by item index; invalid = none
        bool m_outlineNormalsEnabled = true;
        std::unordered_map<size_t, DynamicVertices> m_dynamicVertices;   // keyed by item index
        RhiMemoryUsage m_bufferMemory = RhiMemoryUsage::CpuToGpu;
        bool m_dynamicVertexGpuCopy = false;
        std::vector<uint8_t> m_cpuWritableVertices;   // by item index, from the last Upload
        std::unordered_map<size_t, RhiBufferHandle> m_gpuGeometryPreviousVb;   // item index -> rhiVb before SetGpuGeometry
    };
}

// Same reason as the Foundation headers: the directive sits on
// SasamiEngine so that anything nested under it finds these names by enclosing-namespace lookup.
namespace SasamiEngine { using namespace Renderer; }

namespace SasamiEngine::Renderer { using namespace Scene; }
