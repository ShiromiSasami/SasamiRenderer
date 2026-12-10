#pragma once

#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/RayTracing/RayTracingScene.h"

import Sasami.Common;

#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

// Forward-declare NRD Integration to avoid pulling NRI/NRD headers into every TU.
namespace nrd { struct Integration; }

namespace SasamiEngine::inline Renderer
{
    //
    // GpuSoftwareRayTracer
    // Builds BVH on CPU (SAH, 32-byte nodes), uploads to GPU once per dirty frame,
    // then dispatches Compute Shaders for shadow map and reflection passes.
    // Drop-in successor to SoftwareRayTracer for the raster pipeline.
    //
    class GpuSoftwareRayTracer
    {
    public:
        // ---- Public descriptor types (mirror SoftwareRayTracer for drop-in use) ----

        struct DirectionalShadowMapDesc
        {
            uint32_t width  = 0;
            uint32_t height = 0;
            uint32_t arraySlice = 0;
            uint32_t constantBufferSlot = 0;
            float depthBias = 0.0035f;
            float lightViewProjection[16] = {
                1,0,0,0,
                0,1,0,0,
                0,0,1,0,
                0,0,0,1,
            };
            float inverseLightViewProjection[16] = {
                1,0,0,0,
                0,1,0,0,
                0,0,1,0,
                0,0,0,1,
            };
        };

        struct ReflectionTextureDesc
        {
            uint32_t width  = 0;
            uint32_t height = 0;
            uint32_t updatePhaseCount  = 1;
            uint32_t updatePhaseIndex  = 0;
            float    maxSurfaceRoughness      = 0.45f;
            float    minReflectionEnergy      = 0.02f;
            float    maxPrimaryHitDistance    = 35.0f;
            float    maxReflectionTraceDistance = 60.0f;
            uint32_t samplesPerPixel          = 1;
            uint32_t samplingMode             = 2;  // 0=IS Only, 1=NEE Only, 2=MIS (IS+NEE)
            bool     preserveExistingPixels   = false;
            bool     iblEnabled               = false;
            bool     proceduralSkyEnabled     = false;
            float    iblIntensity             = 1.0f;
            float    iblPrefilterMaxMip       = 0.0f;
            RayTracingFrameDesc frameDesc{};

            // G-Buffer inputs (t6-t8 in the reflection CS).
            // If null, null SRVs are bound and the shader outputs black for all pixels.
            ID3D12Resource* gbufferNormalTex   = nullptr; // R16G16B16A16_FLOAT: N*0.5+0.5 + camera distance in W
            ID3D12Resource* gbufferMaterialTex = nullptr; // R8G8B8A8_UNORM:    roughness.r, metallic.g
            ID3D12Resource* gbufferAlbedoTex   = nullptr; // R8G8B8A8_UNORM:    base color
            ID3D12Resource* iblPrefilterTex    = nullptr; // TextureCube used for reflection-ray misses

            // Native resolution of the G-Buffer textures above.
            // May differ from width/height when reflection is rendered at reduced resolution.
            // Used by the CS to scale Load() coordinates so pixels map to the correct
            // G-Buffer texel rather than a top-left-biased subset of the screen.
            uint32_t gbufferWidth  = 0;
            uint32_t gbufferHeight = 0;

            // Maximum number of reflection bounces per sample ray (1 = single bounce).
            uint32_t maxBounces = 1;
            uint32_t debugView = 0;

            // True when the camera moved since the last frame.
            // Causes forceFullRefresh and disables temporal history accumulation.
            bool cameraChanged = false;

            bool     denoiserEnabled = true;
            float    temporalAlpha = 0.1f;
            // ReSTIR only: reproject the shaded colour onto last frame's history
            // (CS_ReflectionTemporal). motionAlpha replaces temporalAlpha while cameraChanged.
            bool     restirColorTemporal = true;
            float    motionAlpha = 0.25f;
            uint32_t atrousIterations = 3u;
            float    atrousPhiDepth = 0.35f;
        };

        struct AmbientOcclusionTextureDesc
        {
            uint32_t width = 0;
            uint32_t height = 0;
            float inverseViewProjection[16] = {
                1,0,0,0,
                0,1,0,0,
                0,0,1,0,
                0,0,0,1,
            };
            float cameraPosition[3] = {};
            float tMin = 0.001f;
            uint32_t gbufferWidth = 0;
            uint32_t gbufferHeight = 0;
            float radius = 0.75f;
            float power = 1.0f;
            uint32_t sampleCount = 8;
            uint32_t frameIndex = 0;

            ID3D12Resource* gbufferNormalTex = nullptr;
            ID3D12Resource* gbufferMaterialTex = nullptr;
            ID3D12Resource* gbufferAlbedoTex = nullptr;
        };

        // ---- SWRT mode selection ----
        enum class SwrtMode : uint32_t
        {
            Legacy  = 0,   // Single-pass NEE (original)
            ReSTIR  = 1,   // ReSTIR DI + SVGF 6-pass pipeline
        };

        // GPU virtual addresses of internal BVH buffers.
        // Exposed so external compute passes (e.g. IrradianceProbeGrid) can bind
        // the same BVH without duplicating GPU memory.
        struct BvhGpuAddresses
        {
            static constexpr uint32_t MISSING_SWRT_NOT_INITIALIZED = 1u << 0;
            static constexpr uint32_t MISSING_BVH_NODES            = 1u << 1;
            static constexpr uint32_t MISSING_TRIANGLES            = 1u << 2;
            static constexpr uint32_t MISSING_MESH_INFO            = 1u << 3;
            static constexpr uint32_t MISSING_INSTANCES            = 1u << 4;
            static constexpr uint32_t MISSING_TLAS_NODES           = 1u << 5;
            static constexpr uint32_t MISSING_MATERIALS            = 1u << 6;

            D3D12_GPU_VIRTUAL_ADDRESS bvhNodes  = 0;
            D3D12_GPU_VIRTUAL_ADDRESS triangles = 0;
            D3D12_GPU_VIRTUAL_ADDRESS meshInfo  = 0;
            D3D12_GPU_VIRTUAL_ADDRESS instances = 0;
            D3D12_GPU_VIRTUAL_ADDRESS tlasNodes = 0;
            D3D12_GPU_VIRTUAL_ADDRESS materials = 0;
            uint32_t missingMask = 0u;
            bool valid = false;
            // Monotonic counter bumped by UploadBvhBuffers each time it actually destroys+
            // recreates the 6 buffers. Lets a repro log correlate "generation a crashing
            // dispatch was recorded against" with "generation last destroyed at that point".
            uint64_t generation = 0u;
            // RHI handle id backing `instances`, so a repro log can be cross-referenced
            // by exact id against [RhiResourceTrace] created/destroyed handleId=... lines
            // instead of inferring identity from GPU VA (which the driver recycles).
            uint64_t instancesHandleId = 0u;
        };
        BvhGpuAddresses GetBvhGpuAddresses() const;

        struct BvhBuildDiagnostics
        {
            bool lastUploadSucceeded = false;
            uint32_t sceneMeshes = 0u;
            uint32_t sceneInstances = 0u;
            uint32_t sceneMaterials = 0u;
            uint32_t sceneTriangles = 0u;
            uint32_t meshBvhCount = 0u;
            uint32_t tlasNodeCount = 0u;
            uint64_t geometryVersion = 0u;
            uint64_t materialVersion = 0u;
            uint64_t instanceVersion = 0u;
            char lastPhase[64] = {};
            char lastFailure[128] = {};
        };
        const BvhBuildDiagnostics& GetBvhBuildDiagnostics() const { return m_bvhDiagnostics; }

        GpuSoftwareRayTracer();
        ~GpuSoftwareRayTracer();

        GpuSoftwareRayTracer(const GpuSoftwareRayTracer&) = delete;
        GpuSoftwareRayTracer& operator=(const GpuSoftwareRayTracer&) = delete;
        GpuSoftwareRayTracer(GpuSoftwareRayTracer&&) = delete;
        GpuSoftwareRayTracer& operator=(GpuSoftwareRayTracer&&) = delete;

        SwrtMode GetMode() const { return m_swrtMode; }
        void     SetMode(SwrtMode mode) { m_swrtMode = mode; }

        // NRD RELAX denoise of the ReSTIR reflection (render.swrtnrd). Off by default: while off, or
        // when the NRI/NRD integration fails to initialise, the raw shaded result is used instead.
        void SetNrdEnabled(bool enabled) { m_nrdRestart |= enabled && !m_nrdEnabled; m_nrdEnabled = enabled; }
        bool IsNrdEnabled() const { return m_nrdEnabled; }
        bool IsNrdActive() const { return m_nrdEnabled && m_nrdReady && m_nrdIntegration != nullptr; }
        bool HasNrdInitFailed() const { return m_nrdInitFailed; }

        // Called once at startup.
        bool Initialize(IRHIDevice& device);

        // Must be called every frame before Render* calls.
        // Rebuilds BVH if scene is dirty and re-uploads GPU buffers.
        // The CPU BVH rebuild (when needed) runs asynchronously on a JobSystem worker;
        // callers keep rendering against the previous BVH buffers until the build
        // finishes and a later UpdateScene call publishes (uploads) the result.
        void UpdateScene(const RayTracingScene& scene, IRHIDevice& device, CommandList& cmdList);

        // Blocks until any in-flight async BVH build completes. Must be called before
        // destroying this object or before any other code mutates m_scene /
        // m_meshAccelerations, so the worker never outlives the object it operates on.
        void WaitForAsyncBvhBuild();

        // Dispatches shadow compute shader; outTexture must have
        // D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS and be in UAV state on entry.
        // On return the texture is left in UAV state (caller must transition).
        bool RenderDirectionalShadowMap(const DirectionalShadowMapDesc& desc,
                                        IRHIDevice& device,
                                        CommandList& cmdList,
                                        Resource& outTexture,
                                        RayTracingRuntimeStats& outStats);

        // Dispatches reflection compute shader; same UAV state contract as shadow.
        bool RenderReflectionTexture(const ReflectionTextureDesc& desc,
                                     IRHIDevice& device,
                                     CommandList& cmdList,
                                     Resource& outTexture,
                                     RayTracingRuntimeStats& outStats);

        // Populates the internal ReSTIR reflection frame data (no callers at present).
        // scratchTexture must be in UAV state on entry and is left in UAV state.
        bool PrepareReSTIRFrame(const ReflectionTextureDesc& desc,
                                IRHIDevice& device,
                                CommandList& cmdList,
                                Resource& scratchTexture,
                                RayTracingRuntimeStats& outStats);

        bool RenderAmbientOcclusionTexture(const AmbientOcclusionTextureDesc& desc,
                                           IRHIDevice& device,
                                           CommandList& cmdList,
                                           Resource& outTexture,
                                           RayTracingRuntimeStats& outStats);

        // Dispatches SWRT_Shadow_ReSTIR_CS: per pixel ReSTIR DI light pick + shadow ray for the
        // raster deferred lighting. Reads desc.gbufferNormalTex (raster GBufferNormal, in
        // NON_PIXEL_SHADER_RESOURCE state); writes (light index + 1, W * visibility) to outTexture.
        // Independent of the SWRT reflection mode. Uses its own constant slot and descriptor pass
        // so it can run in the same frame as AO and reflections. DX12 only.
        // outTexture must have UAV flag and be in UAV state on entry; left in UAV state on return.
        bool RenderShadowReSTIR(const ReflectionTextureDesc& desc,
                                IRHIDevice& device,
                                CommandList& cmdList,
                                Resource& outTexture,
                                RayTracingRuntimeStats& outStats);

        // Dispatches SWRT_ReSTIR_GI_CS (ReSTIR GI, Ouyang et al. 2021) on the raster GBufferNormal
        // (desc.gbufferNormalTex, NON_PIXEL_SHADER_RESOURCE): initial cosine sample + temporal reuse,
        // then spatial reuse. Writes indirect irradiance E/pi (rgb) and M (a) to outTexture for
        // DeferredLighting_PS. temporal = reuse last frame's reservoirs; spatialSamples = neighbours
        // per pixel (0 = none). Owns its reservoirs, constant slots and descriptor pass. DX12 only.
        // outTexture must have UAV flag and be in UAV state on entry; left in UAV state on return.
        bool RenderReSTIRGI(const ReflectionTextureDesc& desc,
                            IRHIDevice& device,
                            CommandList& cmdList,
                            Resource& outTexture,
                            bool temporal,
                            uint32_t spatialSamples);
        bool IsReSTIRGIReady() const { return m_restirGITemporalPso && m_restirGISpatialPso; }

    public:
        // ---- CPU BVH node (32 bytes, matches HLSL BvhNode in SWRT_Common.hlsli) ----
        // Public so build helpers in the .cpp anonymous namespace can use the type.
        struct BvhNode
        {
            float   boundsMin[3] = {};
            int32_t leftChild    = -1;   // <0 ↁEleaf: firstIndex = ~leftChild
            float   boundsMax[3] = {};
            int32_t rightOrCount = 0;    // leaf: count; interior: right child index

            bool     IsLeaf()        const { return leftChild < 0; }
            uint32_t GetFirstIndex() const { return static_cast<uint32_t>(~leftChild); }
            uint32_t GetIndexCount() const { return static_cast<uint32_t>(rightOrCount); }
            int32_t  GetLeftChild()  const { return leftChild; }
            int32_t  GetRightChild() const { return rightOrCount; }
        };
        static_assert(sizeof(BvhNode) == 32u, "BvhNode must be 32 bytes to match HLSL");

        // ---- TLAS node (same layout as BvhNode) ----
        struct TlasNode
        {
            float   boundsMin[3] = {};
            int32_t leftChild    = -1;   // <0 ↁEleaf: firstInstance = ~leftChild
            float   boundsMax[3] = {};
            int32_t rightOrCount = 0;    // leaf: instanceCount; interior: right child

            bool     IsLeaf()           const { return leftChild < 0; }
            uint32_t GetFirstInstance() const { return static_cast<uint32_t>(~leftChild); }
            uint32_t GetInstanceCount() const { return static_cast<uint32_t>(rightOrCount); }
            int32_t  GetLeftChild()     const { return leftChild; }
            int32_t  GetRightChild()    const { return rightOrCount; }
        };
        static_assert(sizeof(TlasNode) == 32u, "TlasNode must be 32 bytes to match HLSL");

    private:

        // ---- GPU triangle (Möller-Trumbore precomputed + normals + UVs) ----
        // Matches HLSL GpuTriangle in SWRT_Common.hlsli (128 bytes total)
        struct GpuTriangle
        {
            float p0[3];    float pad0;
            float edge1[3]; float pad1;
            float edge2[3]; float pad2;
            float n0[3];    float pad3;
            float n1[3];    float pad4;
            float n2[3];    float pad5;
            float uv0[2];   float uv1[2];
            float uv2[2];   float pad6[2];
        };
        static_assert(sizeof(GpuTriangle) == 128u, "GpuTriangle must be 128 bytes to match HLSL");

        // ---- Mesh info (matches HLSL GpuMeshInfo, 16 bytes) ----
        struct GpuMeshInfo
        {
            uint32_t nodeOffset;
            uint32_t triOffset;
            uint32_t pad0;
            uint32_t pad1;
        };
        static_assert(sizeof(GpuMeshInfo) == 16u, "GpuMeshInfo must be 16 bytes to match HLSL");

        // ---- Instance info (matches HLSL GpuInstanceInfo, 176 bytes) ----
        struct GpuInstanceInfo
        {
            uint32_t meshIndex;
            uint32_t materialIndex;
            uint32_t pad0;
            uint32_t pad1;
            float    world[16];
            float    invWorld[16];
            float    worldBoundsMin[3]; float pad2;
            float    worldBoundsMax[3]; float pad3;
        };
        static_assert(sizeof(GpuInstanceInfo) == 176u, "GpuInstanceInfo must be 176 bytes to match HLSL");

        // ---- Material (matches HLSL GpuMaterial, 64 bytes) ----
        struct GpuMaterial
        {
            float    baseColor[4];
            float    roughness;
            float    metallic;
            float    transmission;
            float    ior;
            float    specularColor[3];
            float    workflow;
            float    emissive[3];
            float    occlusion;  // effective per-material AO baked on CPU (1 = unoccluded)
        };
        static_assert(sizeof(GpuMaterial) == 64u, "GpuMaterial must be 64 bytes to match HLSL");

        // ---- Per-mesh CPU acceleration structure ----
        struct MeshAcceleration
        {
            std::vector<BvhNode>     nodes;
            std::vector<GpuTriangle> triangles;
            uint32_t nodeOffset = 0;
            uint32_t triOffset  = 0;
        };

        // ---- Shadow cbuffer (matches HLSL ShadowFrameConstants, 148 bytes) ----
        struct alignas(256) ShadowFrameConstants
        {
            float    invLightVP[16];
            float    lightVP[16];
            uint32_t width;
            uint32_t height;
            float    tMin;
            float    depthBias;
            uint32_t arraySlice;
        };
        static_assert(sizeof(ShadowFrameConstants) >= 148u);

        // ---- Reflection cbuffer (matches HLSL ReflectionFrameConstants) ----
        struct alignas(256) ReflectionFrameConstants
        {
            float    invVP[16];
            float    cameraPos[3];
            float    tMin;
            uint32_t renderWidth;
            uint32_t renderHeight;
            uint32_t updatePhaseCount;
            uint32_t updatePhaseIndex;
            float    maxSurfaceRoughness;
            float    maxPrimaryHitDistance;
            float    maxReflectionDistance;
            float    minReflectionEnergy;
            float    dirLightDir[3];
            float    dirLightIntensity;
            float    dirLightColor[3];
            float    shadowBias;
            float    ambientColor[3];
            float    ambientIntensity;
            float    iblEnabled;
            float    iblIntensity;
            float    iblPrefilterMaxMip;
            float    proceduralSkyEnabled;
            uint32_t pointLightCount;
            uint32_t spotLightCount;
            uint32_t samplesPerPixel;
            uint32_t samplingMode;  // 0=IS Only, 1=NEE Only, 2=MIS (IS+NEE)
            uint32_t frameIndex;
            uint32_t gbufferWidth;   // native G-Buffer width  (may differ from renderWidth)
            uint32_t gbufferHeight;  // native G-Buffer height (may differ from renderHeight)
            uint32_t maxBounces;     // max reflection bounces per sample (1 = single-bounce)
            uint32_t debugView;
            uint32_t punctualLightFalloff; // RendererEnums::PunctualLightFalloff
            uint32_t pad2;
            uint32_t pad3;
        };
        static_assert(sizeof(ReflectionFrameConstants) >= 208u);

        struct alignas(256) ReflectionTemporalReprojectionConstants
        {
            float invVP[16];
            float prevVP[16];
            float cameraPos[3];
            float pad0;
            float prevCameraPos[3];
            float pad1;
        };
        static_assert(sizeof(ReflectionTemporalReprojectionConstants) == 256u);

        struct alignas(256) AmbientOcclusionFrameConstants
        {
            float invVP[16];
            float cameraPos[3];
            float tMin;
            uint32_t renderWidth;
            uint32_t renderHeight;
            uint32_t sampleCount;
            uint32_t frameIndex;
            float radius;
            float power;
            uint32_t gbufferWidth;
            uint32_t gbufferHeight;
            uint32_t pad0;
            uint32_t pad1;
        };
        static_assert(sizeof(AmbientOcclusionFrameConstants) >= 112u);

        // ---- ReSTIR / SVGF cbuffer (matches all SWRT ReSTIR HLSL shaders, 512-byte slots) ----
        // The first 256 bytes were full; punctualLightFalloff opened a second 256-byte block.
        // Every slot offset must use kReSTIRCbufSlotSize, never a literal 256.
        struct alignas(256) ReSTIRFrameConstants
        {
            float    invVP[16];           // row_major float4x4 g_invVP
            float    prevVP[16];          // row_major float4x4 g_prevVP
            float    cameraPos[3];        // float3 g_cameraPos
            float    tMin;
            uint32_t renderWidth;
            uint32_t renderHeight;
            uint32_t frameIndex;
            uint32_t reservoirWidth;
            float    temporalAlpha;
            float    phiColor;
            float    phiNormal;
            float    phiDepth;
            float    stepWidth;
            float    maxSurfaceRoughness;
            float    maxPrimaryHitDistance;
            float    minReflectionEnergy;
            float    dirLightDir[3];
            float    dirLightIntensity;
            float    dirLightColor[3];
            float    microShadowStrength;  // direct-light micro-shadowing strength [0,1] (Chan 2018)
            float    ambientColor[3];
            float    ambientIntensity;
            uint32_t pointLightCount;
            uint32_t spotLightCount;
            uint32_t cbPad0;               // reused as gbufferWidth by Initial / NRD_Pack
            uint32_t cbPad1;               // reused as gbufferHeight by Initial / NRD_Pack
            uint32_t punctualLightFalloff; // RendererEnums::PunctualLightFalloff
            uint32_t cbPad2[3];
        };
        static_assert(sizeof(ReSTIRFrameConstants) == 512u);
        static constexpr UINT64 kReSTIRCbufSlotSize = sizeof(ReSTIRFrameConstants);

        // ---- GPU light structs for ReSTIR passes ----
        struct GpuPointLightRT
        {
            float pos[3]; float range;
            float colorIntensity[3]; float pad;
        };
        static_assert(sizeof(GpuPointLightRT) == 32u);

        struct GpuSpotLightRT
        {
            float pos[3]; float range;
            float dir[3]; float cosInner;
            float colorIntensity[3]; float cosOuter;
        };
        static_assert(sizeof(GpuSpotLightRT) == 48u);

        // ---- BVH / scene CPU state ----
        // NOTE: m_scene / m_meshAccelerations / m_topLevelNodes / m_topLevelInstanceOrder
        // are only ever touched by the main thread (while m_asyncBvhState != Building) or
        // by the single async build job (while Building). UpdateScene enforces this by
        // returning early whenever a build is in flight.
        RayTracingScene              m_scene;
        std::vector<MeshAcceleration> m_meshAccelerations;
        std::vector<TlasNode>         m_topLevelNodes;
        std::vector<uint32_t>         m_topLevelInstanceOrder;
        uint64_t m_bvhGeometryVersion  = 0;
        uint64_t m_bvhMaterialVersion  = 0;
        uint64_t m_bvhInstanceVersion  = 0;

        void RebuildAccelerationStructures();
        void BuildMeshBvhSah(uint32_t meshIdx);
        void RebuildTlas();

        // ---- Async CPU BVH build (moves RebuildAccelerationStructures off the main thread) ----
        enum class AsyncBvhState : uint8_t { Idle, Building, ReadyToPublish };
        std::atomic<AsyncBvhState> m_asyncBvhState{AsyncBvhState::Idle};
        JobCounter m_asyncBvhCounter;
        uint64_t m_buildingGeometryVersion = 0;   // versions of the snapshot being built
        uint64_t m_buildingMaterialVersion = 0;
        uint64_t m_buildingInstanceVersion = 0;
        bool m_asyncBvhSucceeded = false;

        static void RunAsyncBvhBuildJob(void* userdata);

        // ---- GPU buffers ----
        Resource m_bvhNodesBuffer;      // SRV t0 (DX12 fallback)
        Resource m_triangleBuffer;      // SRV t1 (DX12 fallback)
        Resource m_meshInfoBuffer;      // SRV t2 (DX12 fallback)
        Resource m_instanceBuffer;      // SRV t3 (DX12 fallback)
        Resource m_tlasBuffer;          // SRV t4 (DX12 fallback)
        Resource m_materialBuffer;      // SRV t5 (DX12 fallback)

        // RHI handles (preferred path) — parallel to the 6 fallback Resource fields above
        IRHIDevice*     m_device          = nullptr;
        RhiBufferHandle m_bvhNodesHandle{};
        Resource*       m_bvhNodesCompat  = nullptr;
        RhiBufferHandle m_triangleHandle{};
        Resource*       m_triangleCompat  = nullptr;
        RhiBufferHandle m_meshInfoHandle{};
        Resource*       m_meshInfoCompat  = nullptr;
        RhiBufferHandle m_instanceHandle{};
        Resource*       m_instanceCompat  = nullptr;
        RhiBufferHandle m_tlasHandle{};
        Resource*       m_tlasCompat      = nullptr;
        RhiBufferHandle m_materialHandle{};
        Resource*       m_materialCompat  = nullptr;
        // Bumped by UploadBvhBuffers each time it actually destroys+recreates the 6 BVH
        // buffers above; surfaced via BvhGpuAddresses::generation for crash-log correlation.
        uint64_t m_bvhGeneration = 0u;
        Resource m_frameConstantsBuffer;
        uint8_t* m_frameConstantsMapped = nullptr;
        BvhBuildDiagnostics m_bvhDiagnostics{};

        uint64_t m_uploadedGeometryVersion = UINT64_MAX;
        uint64_t m_uploadedMaterialVersion = UINT64_MAX;
        uint64_t m_uploadedInstanceVersion  = UINT64_MAX;

        // ---- Descriptor heap (GPU-visible CBV_SRV_UAV) ----
        // [0..5]   = BVH SRVs (t0-t5, permanent)
        // [6]      = shadow output UAV (legacy)
        // [7]      = reflection output UAV (legacy)
        // [8..11]  = ReSTIR scratch SRVs (t6-t9, set per-pass)
        // [12..14] = ReSTIR scratch UAVs (u0-u2, set per-pass)
        DescriptorHeap m_descHeap;
        UINT           m_descIncrementSize = 0;

        static constexpr UINT kSrvCount           = 6u;
        static constexpr UINT kShadowUavSlot      = 6u;
        static constexpr UINT kReflectionUavSlot  = 7u;
        static constexpr UINT kScratchSrvBase     = 8u;   // also used as G-Buffer SRV base (legacy path)
        static constexpr UINT kScratchSrvCount    = 4u;
        static constexpr UINT kScratchUavBase     = 12u;
        static constexpr UINT kScratchUavCount    = 3u;   // u0-u2 (NRD Pack needs 3)
        static constexpr UINT kGBufferSrvBase     = 8u;   // t6-t9: Normal, Material, Albedo, IBL Prefilter
        static constexpr UINT kGBufferSrvCount    = 4u;
        static constexpr UINT kReSTIRPassDescBase   = 23u;  // after legacy temporal slots 14-22
        static constexpr UINT kReSTIRPassDescStride = 7u;   // 4 SRV + 3 UAV per pass
        // Pass0-Pass5(NRD Pack) + Pass6/7(A-Trous ping/pong) + Pass8/9 (colour temporal: 6 SRV
        // table in pass 8's 7 slots, 3 UAV table in pass 9's first 3) + Pass10 (ReSTIR raster
        // lighting, RenderShadowReSTIR) + Pass11 (ReSTIR GI, RenderReSTIRGI: SRV 0 = GBufferNormal,
        // UAV 0 = output; both GI dispatches use the same table).
        static constexpr UINT kReSTIRPassCount      = 12u;
        static constexpr int  kReSTIRColorTemporalSrvPass = 8;
        static constexpr int  kReSTIRColorTemporalUavPass = 9;
        static constexpr UINT kReSTIRShadowPass     = 10u;
        static constexpr UINT kReSTIRGIPass         = 11u;
        static constexpr UINT kReSTIRFrameSlots     = 2u;   // double-buffer to avoid WaitForGPU
        static constexpr UINT kTotalDescriptors     = kReSTIRPassDescBase + kReSTIRFrameSlots * kReSTIRPassCount * kReSTIRPassDescStride; // 23+168=191

        // ---- Legacy Compute PSOs ----
        // Root signatures and PSOs below are created through IRhiDevice; the device owns them and this class borrows them.
        ID3D12RootSignature* m_rootSignature = nullptr;
        ID3D12PipelineState* m_shadowPso = nullptr;
        ID3D12PipelineState* m_reflectionPso = nullptr;
        ID3D12PipelineState* m_aoPso = nullptr;

        // ---- Temporal EMA pass (Legacy reflection only) ----
        ID3D12RootSignature* m_reflTemporalRootSignature = nullptr;
        ID3D12PipelineState* m_reflTemporalPso = nullptr;
        ID3D12RootSignature* m_reflAtrousRootSignature = nullptr;
        ID3D12PipelineState* m_reflAtrousPso = nullptr;
        Resource m_reflHistoryA;     // R16G16B16A16_FLOAT, ping-pong A
        Resource m_reflHistoryB;     // R16G16B16A16_FLOAT, ping-pong B
        Resource m_reflHistoryMetaA; // R16G16B16A16_FLOAT, encoded normal + camera distance
        Resource m_reflHistoryMetaB; // R16G16B16A16_FLOAT, encoded normal + camera distance
        Resource m_reflHistoryMaterialA; // R16G16B16A16_FLOAT, roughness + metallic + AO
        Resource m_reflHistoryMaterialB; // R16G16B16A16_FLOAT, roughness + metallic + AO
        Resource m_reflAtrousScratch; // R16G16B16A16_FLOAT, spatial filter scratch
        uint32_t m_reflHistoryWidth  = 0;
        uint32_t m_reflHistoryHeight = 0;
        bool     m_reflHistoryPingA  = true;   // true = A is write side this frame
        // Which path last wrote the history above (Legacy and ReSTIR share it); a switch, or
        // None after a frame that skipped it, discards it so nobody blends a foreign or stale image.
        enum class ReflectionHistoryOwner : uint8_t { None, Legacy, ReSTIR };
        ReflectionHistoryOwner m_reflHistoryOwner = ReflectionHistoryOwner::None;
        // Descriptor slots 14-22 (ReSTIR range is unused in Legacy mode):
        //   14 = SRV current-frame reflection (t0)
        //   15 = SRV history read side        (t1)
        //   16 = SRV current surface metadata (t2)
        //   17 = SRV history surface metadata (t3)
        //   18 = SRV current material metadata (t4)
        //   19 = SRV history material metadata (t5)
        //   20 = UAV history write side       (u0)
        //   21 = UAV surface metadata write   (u1)
        //   22 = UAV material metadata write  (u2)
        static constexpr UINT kTemporalSrvBase = 14u;  // t0-t5
        static constexpr UINT kTemporalUavBase = 20u;  // u0-u2

        // ---- ReSTIR root signature + PSOs ----
        ID3D12RootSignature* m_restirRootSignature = nullptr;
        ID3D12PipelineState* m_restirInitialPso = nullptr;
        ID3D12PipelineState* m_restirTemporalPso = nullptr;
        ID3D12PipelineState* m_restirSpatialPso = nullptr;
        ID3D12PipelineState* m_restirShadePso = nullptr;
        ID3D12PipelineState* m_nrdPackPso = nullptr;
        ID3D12PipelineState* m_shadowReSTIRPso = nullptr;
        ID3D12PipelineState* m_restirATrousPso = nullptr;  // A-Trous spatial denoiser
        ID3D12PipelineState* m_restirGITemporalPso = nullptr;  // optional: null leaves ReSTIR DI working
        ID3D12PipelineState* m_restirGISpatialPso = nullptr;

        // ---- ReSTIR GPU resources ----
        Resource m_gBufferTexture;         // R16G16B16A16_FLOAT  W×H
        Resource m_prevGBufferTexture;     // R16G16B16A16_FLOAT  W×H
        Resource m_reservoirBuffer[3];     // RWStructuredBuffer<Reservoir> W×H  [0]=initial/spatial, [1]/[2]=temporal ping-pong
        Resource m_prevColorTexture;       // R16G16B16A16_FLOAT  W×H
        Resource m_shadedColorTexture;     // R16G16B16A16_FLOAT  W×H  (Pass4 output)
        Resource m_hitPositionTexture;     // R16G16B16A16_FLOAT: secondary hit world position.xyz + valid
        Resource m_hitMaterialTexture;     // R16G16B16A16_FLOAT: secondary hit baseColor.rgb + roughness
        // ---- NRD textures ----
        Resource m_nrdDiffIn;             // RGBA16F  EIN_DIFF_RADIANCE_HITDIST
        Resource m_nrdViewZ;              // R16F     EIN_VIEWZ
        Resource m_nrdNormalRoughness;    // R10G10B10A2   EIN_NORMAL_ROUGHNESS
        Resource m_nrdMotionVec;          // RG16F    EIN_MV  (zeroed, no motion vecs yet)
        Resource m_nrdDiffOut;            // RGBA16F  EOUT_DIFF_RADIANCE_HITDIST
        // ---- A-Trous denoising ----
        Resource m_atrousPingPong;        // RGBA16F  Eping-pong buffer for A-Trous passes
        bool     m_atrousReady = false;

        // ---- Light data upload buffer (persistently mapped, per-frame) ----
        // Layout: GpuPointLightRT[kMaxPointLights] | GpuSpotLightRT[kMaxSpotLights]
        Resource m_lightDataBuffer;
        uint8_t* m_lightDataMapped = nullptr;
        static constexpr uint32_t kMaxPointLights = 512u;
        static constexpr uint32_t kMaxSpotLights  = 256u;

        // ---- ReSTIR constants buffer (8 x kReSTIRCbufSlotSize bytes, persistently mapped) ----
        // Slot 0: base constants (passes 1-5); the Legacy temporal pass reuses it for its b1
        // Slots 1-5: A-Trous variants (stepWidth=1,2,4,8,16)
        // Slot 6: shadow ReSTIR constants (RenderShadowReSTIR only)
        // Slot 7: ReSTIR colour temporal reprojection (b1, ReflectionTemporalReprojectionConstants)
        // Slots 8/9: ReSTIR GI constants, alternating by frame (RenderReSTIRGI only)
        Resource m_restirConstantsBuffer;
        uint8_t* m_restirConstantsMapped = nullptr;
        static constexpr uint32_t kReSTIRCbufSlotCount = 10u;
        static constexpr uint32_t kReSTIRColorTemporalCbufSlot = 7u;
        static constexpr uint32_t kReSTIRGICbufSlot = 8u;

        // ---- ReSTIR GI state (RenderReSTIRGI) ----
        // Two per-pixel reservoir buffers, ping-ponged by frame: this frame's temporal output and
        // last frame's (history). 48 bytes each, GIReservoir in SWRT_ReSTIR_GI_CS.hlsl.
        static constexpr UINT64 kReSTIRGIReservoirStride = 48u;
        Resource m_restirGIReservoir[2];
        uint32_t m_restirGIWidth  = 0;
        uint32_t m_restirGIHeight = 0;
        uint32_t m_restirGIFrameIndex = 0;
        bool     m_restirGIHistoryValid = false;
        float    m_restirGIPrevVP[16] = {};

        // ---- ReSTIR frame state ----
        uint32_t m_restirWidth       = 0;
        uint32_t m_restirHeight      = 0;
        uint32_t m_restirFrameIndex  = 0;
        uint32_t m_restirShadowFrameIndex = 0;  // RNG seed + descriptor frame slot of RenderShadowReSTIR
        bool     m_restirPipelineReady = false;
        bool     m_nrdReady            = false;
        float    m_prevVP[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
        float    m_prevReflectionCameraPos[3] = {};

        // ---- NRD integration ----
        std::unique_ptr<nrd::Integration> m_nrdIntegration;
        bool     m_nrdEnabled    = false;
        bool     m_nrdInitFailed = false;   // no retry every frame after a failed RecreateD3D12
        uint32_t m_nrdFrameIndex = 0;       // NRD wants +1 per NewFrame; m_restirFrameIndex also moves in Legacy
        bool     m_nrdRestart    = false;   // set on 0 -> 1: the history is from before the camera moved while off

        SwrtMode m_swrtMode = SwrtMode::Legacy;
        bool m_initialized = false;

        // ---- Private helpers ----
        bool CreatePipelines(IRHIDevice& device);
        bool CreateReSTIRPipelines(IRHIDevice& device);
        bool AllocateReSTIRBuffers(IRHIDevice& device, uint32_t w, uint32_t h);
        // (Re)allocates the m_reflHistory* textures at w x h. outFirstFrame is true when the
        // history holds nothing usable (new size, or written by the other SWRT mode).
        bool EnsureReflectionHistory(IRHIDevice& device, uint32_t w, uint32_t h,
                                     bool fromReSTIR, bool& outFirstFrame);
        bool UploadBvhBuffers(IRHIDevice& device);
        bool AllocateNrdBuffers(IRHIDevice& device, uint32_t w, uint32_t h);
        bool InitializeNrdIntegration(IRHIDevice& device, uint32_t w, uint32_t h);
        bool CreateOrUpdateBuffer(IRHIDevice& device,
                                  const void* data, UINT64 byteSize,
                                  Resource& outBuffer);
        void UpdateTextureUav(ID3D12Device* dev, Resource& texture,
                              DXGI_FORMAT format, UINT slotIndex, UINT arraySize = 1u);
        void FillShadowConstants(const DirectionalShadowMapDesc& desc,
                                 ShadowFrameConstants& out) const;
        void FillReflectionConstants(const ReflectionTextureDesc& desc,
                                     ReflectionFrameConstants& out) const;
        void FillAmbientOcclusionConstants(const AmbientOcclusionTextureDesc& desc,
                                           AmbientOcclusionFrameConstants& out) const;
        void FillReSTIRConstants(const ReflectionTextureDesc& desc,
                                  float stepWidth, ReSTIRFrameConstants& out) const;
        // Copies desc's point / spot lights into m_lightDataMapped (capped at kMaxPointLights /
        // kMaxSpotLights, same order as the raster light buffers) and returns the counts.
        void UploadReSTIRLights(const ReflectionTextureDesc& desc,
                                uint32_t& outPointCount, uint32_t& outSpotCount);
        void SetScratchTexSRV(ID3D12Device* dev, Resource& tex,
                               DXGI_FORMAT fmt, UINT slot);
        void SetScratchTexUAV(ID3D12Device* dev, Resource& tex,
                               DXGI_FORMAT fmt, UINT slot);
        bool RenderReflectionTextureReSTIR(const ReflectionTextureDesc& desc,
                                            IRHIDevice& device,
                                            CommandList& cmdList,
                                            Resource& outTexture,
                                            RayTracingRuntimeStats& outStats);
    };

} // namespace SasamiEngine::Renderer
