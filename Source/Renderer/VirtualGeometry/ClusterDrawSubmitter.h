#pragma once

#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Resources/FrameConstantRing.h"
#include "Renderer/Scene/CameraState.h"
#include "Renderer/Scene/MeshBuffer.h"
#include "Renderer/Scene/SceneSubmitter.h"
#include "Renderer/Structures/RendererEnums.h"
#include "Renderer/Structures/Texture.h"
#include "Renderer/VirtualGeometry/ClusterDagGpuBuffer.h"
#include "Renderer/VirtualGeometry/ClusterGpuCulling.h"
#include "Renderer/VirtualGeometry/ClusterInstanceBuffer.h"
#include "Renderer/VirtualGeometry/ClusterMaterialTable.h"
#include "Renderer/VirtualGeometry/ClusterVertexRaster.h"

#include <cstdint>
#include <vector>

namespace SasamiEngine::Renderer
{
    class ClusterHzb;
    namespace Resources { class RenderPipelineStateCache; }
    using Resources::RenderPipelineStateCache;

    // SDF face shadow for the mesh-shader GBuffer PSs (ToonFaceShadow.hlsli). Copied into
    // CameraCB extra3..extra5, because those root signatures have no LightCB.
    struct ClusterToonFaceShadow
    {
        bool enabled = false;
        float toLight[3] = { 0.0f, 1.0f, 0.0f }; // unit vector towards the directional light
        float forward[3] = { 0.0f, 0.0f, 1.0f };
        float right[3] = { 1.0f, 0.0f, 0.0f };
        float softness = 0.0f;
        GpuDescriptorHandle mapSrv{};   // direct path, root [12]; 0 = fall back to defaultEmissive / null
        uint32_t mapSrvIndex = 0xFFFFFFFFu; // indirect path, bindless index; 0xFFFFFFFF = null texture
    };

    struct ClusterDrawInputs
    {
        IRhiCommandEncoder* encoder = nullptr;
        CommandList* cmdList = nullptr;
        RenderPipelineStateCache* pipelineStateCache = nullptr;
        DescriptorHeap* srvHeap = nullptr;
        const Viewport* viewport = nullptr;
        const Rect* scissorRect = nullptr;
        FrameConstantRing* frameConstants = nullptr; // this frame slot's camera CB ring
        uint64_t frameFenceValue = 0; // FrameContext::fenceValue: ClusterVertexRaster::Select starts a new frame on change
        const CameraState* camera = nullptr;
        const std::vector<SceneSubmitter::DrawItem>* drawItems = nullptr;
        const MeshBuffer* meshBuffer = nullptr;
        const ClusterDagGpuBuffer* clusterBuffer = nullptr;
        RendererEnums::AmbientOcclusionMode effectiveAoMode = RendererEnums::AmbientOcclusionMode::MaterialOnly;
        const Texture* defaultAlbedo = nullptr;
        const Texture* defaultOcclusion = nullptr;
        const Texture* defaultNormal = nullptr;
        const Texture* defaultEmissive = nullptr;
        GpuDescriptorHandle nullTextureSrv{};
        ClusterToonFaceShadow toonFace{};
        float lodThresholdPx = 1.0f;
        // Virtual-geometry debug colouring (0 = off). Main view only; shadow views have no PS.
        uint32_t debugMode = 0u;
        // render.vgraster: Cpu / Compute draw through vertexRaster (ClusterVertex_VS) instead of AS/MS.
        ClusterRasterMode rasterMode = ClusterRasterMode::MeshShader;
        ClusterVertexRaster* vertexRaster = nullptr;
        uint32_t frameIndex = 0; // back-buffer index: picks vertexRaster's per-frame buffers
    };

    struct ClusterDrawStats
    {
        uint32_t itemsConsidered = 0;
        uint32_t itemsDrawn = 0;
        uint32_t clustersDispatched = 0;
    };

    // Depth-only counterpart of ClusterDrawInputs for a single directional-shadow cascade.
    // The caller (LightSystem, via RenderPassExecutionServices::drawClusterShadowItems) has
    // already set the cascade DSV, viewport and scissor before invoking DrawShadow.
    struct ClusterShadowDrawInputs
    {
        IRhiCommandEncoder* encoder = nullptr;
        CommandList* cmdList = nullptr;
        RenderPipelineStateCache* pipelineStateCache = nullptr;
        FrameConstantRing* frameConstants = nullptr; // this frame slot's camera CB ring
        const std::vector<SceneSubmitter::DrawItem>* drawItems = nullptr;
        const MeshBuffer* meshBuffer = nullptr;
        const ClusterDagGpuBuffer* clusterBuffer = nullptr;
        const float* lightViewProjection = nullptr; // row-major float[16] of the active cascade
        float texelsPerWorldUnit = 0.0f;             // shadow-map texels per world unit for this cascade
        float lodThresholdPx = 1.0f;                 // in shadow-map texels
    };

    // GPU-driven counterpart of ClusterShadowDrawInputs for a single directional-shadow
    // cascade: the compute cluster-selection pass (ClusterGpuCulling) replaces the CPU
    // frustum-cull/DispatchMesh loop, and an ExecuteIndirect call replaces the per-item
    // DispatchMesh submission. One instance/view slot per cascade.
    struct ClusterShadowIndirectInputs
    {
        CommandList* cmdList = nullptr;
        RenderPipelineStateCache* pipelineStateCache = nullptr;
        DescriptorHeap* srvHeap = nullptr;
        FrameConstantRing* frameConstants = nullptr; // this frame slot's camera CB ring
        ClusterGpuCulling* culling = nullptr;
        const ClusterInstanceBuffer* instances = nullptr;
        const ClusterDagGpuBuffer* clusterBuffer = nullptr;
        uint32_t frameIndex = 0;
        uint32_t viewSlot = 0;
        const float* lightViewProjection = nullptr; // row-major float[16] of the active cascade
        float texelsPerWorldUnit = 0.0f;             // shadow-map texels per world unit for this cascade
        float lodThresholdPx = 1.0f;                 // in shadow-map texels
        D3D12_GPU_VIRTUAL_ADDRESS pageOffsetTableVA = 0; // per-group page byte offset in the pool; 0xFFFFFFFF = not resident
        D3D12_GPU_VIRTUAL_ADDRESS pagePoolVA = 0;        // GPU page pool backing the resident cluster/vertex/triangle data
        bool selectOnly = false;    // diagnostic: select, but skip the draw (see RenderSettings)
        bool collectStats = false;  // opt in to the select-CS traversal counters (render.clusterselectstats)
        // `render.gputime detail 1`: Shadow.Reset/Select/Args/Draw_c<cascade> detail scopes. Not owned.
        GpuTimestampProfiler* detailProfiler = nullptr;
        uint32_t cascadeIndex = 0;
        // VG-a two-pass occlusion of this cascade (render.vgocclusion shadow 1): pass 1 tests against
        // hzb as built from this cascade last frame, then hzb is rebuilt from the cascade's rect of
        // shadowMapResource (the whole cascade array, DEPTH_WRITE while the pass runs) through
        // shadowArraySrv (Texture2DArray SRV) at shadowMapSize >> hzbReduceShift, and the occluded
        // clusters are retested and drawn in pass 2. Off when hzb is null or selectOnly is set.
        ClusterHzb* hzb = nullptr;
        ID3D12Resource* shadowMapResource = nullptr;
        D3D12_GPU_DESCRIPTOR_HANDLE shadowArraySrv{};
        uint32_t shadowMapSize = 0;     // this cascade's size (smaller for the far cascades of the atlas)
        uint32_t hzbReduceShift = 0;
        // Where the cascade lives in shadowMapResource (ShadowMapManager::CascadeRect): slice and
        // texel origin. Slice = cascadeIndex and origin 0 for the array layout.
        uint32_t shadowSlice = 0;
        uint32_t shadowOriginX = 0;
        uint32_t shadowOriginY = 0;
    };

    // GPU-driven counterpart of ClusterDrawInputs for the camera's GBuffer view: the same
    // ClusterGpuCulling select pass the cascades use (viewSlot ClusterGpuCulling::kMainViewSlot,
    // perspective LOD/frustum test), then one ExecuteIndirect DispatchMesh with the GBuffer MS/PS.
    // Per-instance materials come from ClusterMaterialTable (parallel to the instance list) and
    // textures through the bindless heap, instead of per-draw CBs and descriptor tables.
    // The caller has already bound the GBuffer render targets and depth (MeshShaderRenderPass).
    struct ClusterMainIndirectInputs
    {
        IRhiCommandEncoder* encoder = nullptr;
        CommandList* cmdList = nullptr;
        RenderPipelineStateCache* pipelineStateCache = nullptr;
        DescriptorHeap* srvHeap = nullptr;
        const Viewport* viewport = nullptr;
        const Rect* scissorRect = nullptr;
        FrameConstantRing* frameConstants = nullptr; // this frame slot's camera CB ring
        const CameraState* camera = nullptr;
        ClusterGpuCulling* culling = nullptr;
        const ClusterInstanceBuffer* instances = nullptr;
        const ClusterMaterialTable* materials = nullptr;
        const ClusterDagGpuBuffer* clusterBuffer = nullptr;
        uint32_t frameIndex = 0;
        uint32_t viewSlot = ClusterGpuCulling::kMainViewSlot;
        float lodThresholdPx = 1.0f;                     // in screen pixels
        uint32_t debugMode = 0u;                         // render.clusterdebug, as in ClusterDrawInputs
        uint32_t nullTextureSrvIndex = 0;                // bindless heap index of the null Texture2D SRV
        ClusterToonFaceShadow toonFace{};
        D3D12_GPU_VIRTUAL_ADDRESS pageOffsetTableVA = 0; // per-group page byte offset in the pool; 0xFFFFFFFF = not resident
        D3D12_GPU_VIRTUAL_ADDRESS pagePoolVA = 0;        // GPU page pool backing the resident cluster/vertex/triangle data
        bool collectStats = false;                       // render.clusterselectstats
        // VG-a two-pass occlusion (render.vgocclusion): pass 1 tests against hzb as built last frame,
        // then hzb is rebuilt from depthResource / depthSrv (DEPTH_WRITE while the pass runs) and the
        // occluded clusters are retested and drawn in pass 2. Off when hzb is null.
        ClusterHzb* hzb = nullptr;
        ID3D12Resource* depthResource = nullptr;
        D3D12_GPU_DESCRIPTOR_HANDLE depthSrv{};
    };

    // Per-draw submission loop for the virtual-geometry mesh-shader path. Frustum-culls the
    // static opaque DrawItems, packs the same MaterialConstants layout the VS OpaqueGBuffer
    // loop uses into the per-draw CameraCB (root [5]), binds the cluster/vertex buffers of the
    // mesh-shader root signature (root [0]/[1]/[2]/[9]/[10]) and the per-draw model/cluster-range
    // root constants (root [3]), then dispatches one amplification-shader threadgroup per 64
    // clusters via DispatchMesh.
    class ClusterDrawSubmitter
    {
    public:
        static ClusterDrawStats Draw(const ClusterDrawInputs& in);

        // Depth-only variant used by the directional-shadow cascades. Same cluster culling and
        // DispatchMesh submission as Draw, but with the shadow AS/MS PSO (no PS, no textures, no
        // material CB) and the cascade's light-space view-projection instead of the camera's.
        static ClusterDrawStats DrawShadow(const ClusterShadowDrawInputs& in);

        // GPU-driven variant of DrawShadow: one ClusterGpuCulling::RecordSelect compute
        // dispatch followed by one ExecuteIndirect DispatchMesh call, instead of the CPU
        // frustum-cull loop and one DispatchMesh per DrawItem.
        static ClusterDrawStats DrawShadowIndirect(const ClusterShadowIndirectInputs& in);

        // GPU-driven variant of Draw for the main view (see ClusterMainIndirectInputs).
        static ClusterDrawStats DrawMainIndirect(const ClusterMainIndirectInputs& in);

        // render.procmesh: a tilesPerSide x tilesPerSide terrain of tileSize-metre tiles centred on the
        // world origin, generated by ProceduralMeshlet_AS/MS with no vertex or index buffer. Uses the
        // camera, viewport, frame constants, default textures and debugMode of 'in'; drawItems,
        // meshBuffer and clusterBuffer are not read. Returns false when nothing was recorded.
        static bool DrawProcedural(const ClusterDrawInputs& in, uint32_t tilesPerSide, float tileSize);

        // render.tessellation 2: the opaque DrawItems (only the dynamic-vertex ones when
        // dynamicVerticesOnly) through PhongTessMeshlet_AS/MS, which apply the Phong tessellation of the
        // HS/DS GBuffer path with one AS thread per input triangle and one MS group per tessellated
        // triangle. Uses drawItems, meshBuffer, camera, frame constants, textures and debugMode of 'in';
        // clusterBuffer is not read. Returns false before recording anything when the PSO or
        // ID3D12GraphicsCommandList6 is unavailable, or when one of those items cannot be drawn here
        // (indirect arguments, no indices, too many triangles), so the caller can draw the HS/DS path instead.
        static bool DrawPhongTessellation(const ClusterDrawInputs& in, bool dynamicVerticesOnly);
    };
}

// Same reason as the Foundation headers: the directive sits on
// SasamiEngine so that anything nested under it finds these names by enclosing-namespace lookup.
namespace SasamiEngine { using namespace Renderer; }
