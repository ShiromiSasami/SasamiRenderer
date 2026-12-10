#pragma once

#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/VirtualGeometry/ClusterDagGpuBuffer.h"

#include <cstdint>
#include <vector>

namespace SasamiEngine::inline Renderer
{
    // render.vgraster: how ClusterDrawSubmitter::Draw selects and rasterizes the clusters.
    enum class ClusterRasterMode : uint32_t
    {
        MeshShader = 0, // AS culls, MS emits the triangles (needs Mesh Shader Tier 1)
        Cpu        = 1, // JobSystem workers cull on the CPU, ClusterVertex_VS draws one instance per cluster
        Compute    = 2, // ClusterVertexCull_CS culls, ExecuteIndirect DrawInstanced per item
        WorkGraph  = 3, // ClusterVertexCull_WG (D3D12 work graph) culls, drawn as Compute; Compute when unsupported
    };

    // One draw item as the selection sees it: the mesh's cluster range and its world transform.
    struct ClusterVertexItem
    {
        const float* model = nullptr; // row-major float[16]
        uint32_t clusterOffset = 0;   // absolute first cluster (ClusterDagGpuBuffer::MeshRange)
        uint32_t clusterCount = 0;
        bool coneCull = false;        // drop back-facing clusters (single-sided material)
    };

    // Camera values of the LOD / frustum / cone test (same as the AS gets through CameraCB).
    struct ClusterVertexView
    {
        const float* viewProjection = nullptr; // row-major float[16]
        float cameraPos[3] = { 0.0f, 0.0f, 0.0f };
        float lodThresholdPx = 1.0f;
        float projScale = 0.0f; // proj[5] * 0.5 * viewport height
        float zNear = 0.05f;
    };

    // Mesh-shader-free virtual-geometry GBuffer draw (render.vgraster cpu|compute). Both modes
    // select the same LOD cut as MeshShader_AS.hlsl and draw each visible cluster as one instance
    // of kClusterMaxTriangles * 3 vertices with ClusterVertex_VS (the UE5 Nanite hardware-raster
    // vertex-shader fallback), so they also run on GPUs without mesh shaders. The CPU mode runs the
    // test on the JobSystem workers and uploads the visible list; the compute mode runs it in
    // ClusterVertexCull_CS and draws through ExecuteIndirect with GPU-written DrawInstanced args.
    // The work graph mode runs the same test as a D3D12 work graph (ClusterVertexCull_WG, needs
    // Work Graphs Tier 1.0 and SM 6.8) and draws like the compute mode. Per-frame data is suballocated linearly from one set of buffers per frame index, so the
    // same frame may draw several views. DX12-only debt, like the rest of the cluster path.
    class ClusterVertexRaster
    {
    public:
        // Per item: the first entry of the item in the visible list (DrawCB.clusterOffset for
        // ClusterVertex_VS) and, in the CPU mode, the number of visible clusters.
        struct Selection
        {
            uint32_t visibleBase = 0;
            uint32_t visibleCount = 0;
        };

        ~ClusterVertexRaster();

        bool Initialize(GraphicsDevice& device, uint32_t frameCount);
        void Release();
        bool IsValid() const { return m_valid; }
        // The work graph was created; otherwise ClusterRasterMode::WorkGraph runs the compute shader.
        bool IsWorkGraphValid() const { return m_workGraph != nullptr; }

        // Records (compute) or computes (CPU) the visible clusters of items for this frame index.
        // fenceValue is FrameContext::fenceValue: a new value starts a new frame in the slot.
        // Must be called before BindGraphics: the compute mode replaces the pipeline state.
        bool Select(ClusterRasterMode mode, CommandList& cmdList, uint32_t frameIndex, uint64_t fenceValue,
                    const ClusterDagGpuBuffer& clusters, const ClusterVertexView& view,
                    const std::vector<ClusterVertexItem>& items, std::vector<Selection>& outSelection);

        // Root signature (same layout as the mesh-shader one plus [13] t10 = visible list),
        // GBuffer PSO, topology and the visible list. Call after Select.
        // cullVariant: 0 = cull none (render.cull gbuffer=none|material), 1 = back, 2 = front.
        bool BindGraphics(CommandList& cmdList, uint32_t cullVariant);
        ID3D12RootSignature* GetRootSignature() const { return m_graphicsRootSignature; }

        // Draws item itemIndex of the last Select (DrawCB root constants already set).
        void DrawItem(CommandList& cmdList, uint32_t itemIndex, const Selection& selection);

        // Pure CPU form of the per-cluster test of MeshShader_AS.hlsl, used by the CPU mode.
        static bool IsClusterSelected(const GpuClusterDesc& cluster, const std::vector<GpuGroupDesc>& groups,
                                      const float model[16], float worldScale, bool coneCull,
                                      const float frustumPlanes[6][4], const ClusterVertexView& view);

    private:
        struct Buffer
        {
            RhiBufferHandle handle{};
            Resource* resource = nullptr;
            uint8_t* mapped = nullptr; // upload buffers only
            uint64_t capacity = 0;     // bytes
            uint64_t cursor = 0;       // bytes used in the current frame
            D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
        };
        struct FrameSlot
        {
            Buffer upload;   // CPU mode: visible list; compute mode: CullCB + ItemRecords
            Buffer gpuList;  // compute mode: visible list written by ClusterVertexCull_CS
            Buffer args;     // compute mode: D3D12_DRAW_ARGUMENTS per item
            uint64_t fenceValue = ~0ull;
            std::vector<RhiBufferHandle> retired; // grown-out buffers still read by this frame's commands
        };

        bool CreatePipelines();
        // Optional: leaves m_workGraph null (and logs why) when the device or compiler lacks work graphs.
        void CreateWorkGraph();
        // Suballocates bytes from buffer, growing it (and retiring the old one) when it is full.
        // Returns the byte offset, or UINT64_MAX on failure.
        uint64_t Allocate(FrameSlot& slot, Buffer& buffer, uint64_t bytes, bool upload);
        void DestroyBuffer(Buffer& buffer);
        void Transition(CommandList& cmdList, Buffer& buffer, D3D12_RESOURCE_STATES state);

        GraphicsDevice* m_device = nullptr;
        bool m_valid = false;
        std::vector<FrameSlot> m_slots;
        std::vector<std::vector<uint32_t>> m_cpuVisible; // CPU mode: per-item results of the workers

        // Borrowed from the device (created through IRhiDevice, released with it). Kept across
        // Release() so a later Initialize on the same device reuses them instead of creating more.
        GraphicsDevice* m_pipelineDevice = nullptr;
        RhiPipelineLayoutHandle m_graphicsLayout{};
        ID3D12RootSignature* m_graphicsRootSignature = nullptr;
        ID3D12PipelineState* m_gbufferPso[3] = {}; // cull none / back / front
        RhiPipelineLayoutHandle m_cullLayout{};
        ID3D12RootSignature* m_cullRootSignature = nullptr;
        ID3D12PipelineState* m_cullPso = nullptr;
        ComPtr<ID3D12CommandSignature> m_drawSignature;

        // Work graph mode (render.vgraster workgraph). One backing memory, used by one
        // DispatchGraph at a time (the queue runs the frames in order).
        ComPtr<ID3D12StateObject> m_workGraph;
        D3D12_PROGRAM_IDENTIFIER m_workGraphProgram{};
        UINT m_workGraphEntry = 0;
        RhiBufferHandle m_workGraphBacking{};
        Resource* m_workGraphBackingResource = nullptr;
        uint64_t m_workGraphBackingBytes = 0;
        bool m_workGraphNeedsInit = true; // D3D12_SET_WORK_GRAPH_FLAG_INITIALIZE on the first SetProgram
        bool m_workGraphFallbackLogged = false;

        // Bound by BindGraphics / used by DrawItem for the current Select.
        ClusterRasterMode m_mode = ClusterRasterMode::Cpu;
        ClusterRasterMode m_loggedMode = ClusterRasterMode::MeshShader; // last mode whose first Select was logged (ms never calls Select, so cpu -> ms -> cpu logs once)
        FrameSlot* m_current = nullptr;
        D3D12_GPU_VIRTUAL_ADDRESS m_listVA = 0;
        uint64_t m_argsOffset = 0;
    };
}
