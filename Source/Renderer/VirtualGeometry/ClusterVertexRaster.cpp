#define NOMINMAX
#include "Renderer/VirtualGeometry/ClusterVertexRaster.h"

#include "d3dx12.h"
import Sasami.Common;
#include "Renderer/Culling/Frustum.h"
#include "Renderer/Resources/ShaderCompilationService.h"

#include <algorithm>
#include <cassert>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace SasamiEngine::inline Renderer
{
    namespace
    {
        constexpr uint32_t kClusterMaxTriangles = 128u; // MeshShader_Common.hlsli
        constexpr uint32_t kInvalidIndex = 0xFFFFFFFFu;
        constexpr uint32_t kCullGroupsX = 1024u;        // 2D dispatch, as ClusterGpuCulling does
        constexpr uint64_t kAllocAlignment = 256u;      // root CBV alignment; also fine for root SRVs
        constexpr uint64_t kInitialUploadBytes = 1ull << 20;
        constexpr uint64_t kInitialListBytes = 1ull << 20;
        constexpr uint64_t kInitialArgsBytes = 64ull << 10;
        constexpr uint32_t kWorkGraphGroupSize = 64u;     // ClusterVertexCull_WG.hlsl NumThreads
        constexpr uint32_t kWorkGraphMaxGrid = 65535u;    // ClusterVertexCull_WG.hlsl NodeMaxDispatchGrid
        constexpr const wchar_t* kWorkGraphName = L"ClusterVertexCullGraph";

        // Must match ClusterVertexCull_CS.hlsl ItemRecord.
        struct ItemRecord
        {
            float model[16];
            uint32_t clusterOffset;
            uint32_t clusterCount;
            uint32_t visibleBase;
            uint32_t coneCull;
        };
        static_assert(sizeof(ItemRecord) == 80);

        // Must match ClusterVertexCull_CS.hlsl CullCB.
        struct CullCBData
        {
            float viewProj[16];
            float cameraPos[3];
            float lodThresholdPx;
            float projScale;
            float zNear;
            uint32_t itemCount;
            uint32_t groupsX;
        };
        static_assert(sizeof(CullCBData) == 96);

        // Row-vector point transform, mul(float4(p, 1), m) in HLSL.
        void TransformPoint(const float p[3], const float m[16], float out[3])
        {
            for (int j = 0; j < 3; ++j) {
                out[j] = p[0] * m[j] + p[1] * m[4 + j] + p[2] * m[8 + j] + m[12 + j];
            }
        }

        float RowLength(const float m[16], int row)
        {
            const float* r = m + row * 4;
            return std::sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
        }

        float Distance(const float a[3], const float b[3])
        {
            const float d[3] = { a[0] - b[0], a[1] - b[1], a[2] - b[2] };
            return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        }

        // MeshShader_Common.hlsli ScreenErrorPx (perspective) of a group placed by model.
        float GroupScreenErrorPx(const GpuGroupDesc& g, const float model[16], float worldScale,
                                 const ClusterVertexView& view)
        {
            float wc[3];
            TransformPoint(g.center, model, wc);
            const float d = (std::max)(Distance(wc, view.cameraPos) - g.radius * worldScale, view.zNear);
            return g.error * worldScale / d * view.projScale;
        }

        // MeshShader_Common.hlsli IsClusterBackfacing.
        bool IsClusterBackfacing(uint32_t coneAxisCutoffS8, const float worldCenter[3], float worldRadius,
                                 const float model[16], const float cameraPos[3])
        {
            const int8_t s8[4] = { static_cast<int8_t>(coneAxisCutoffS8 & 0xFFu),
                                   static_cast<int8_t>((coneAxisCutoffS8 >> 8) & 0xFFu),
                                   static_cast<int8_t>((coneAxisCutoffS8 >> 16) & 0xFFu),
                                   static_cast<int8_t>((coneAxisCutoffS8 >> 24) & 0xFFu) };
            if (s8[3] >= 127) {
                return false;
            }
            float axis[3];
            for (int j = 0; j < 3; ++j) {
                axis[j] = (s8[0] * model[j] + s8[1] * model[4 + j] + s8[2] * model[8 + j]) / 127.0f;
            }
            const float axisLength = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
            if (axisLength <= 0.0f) {
                return false;
            }
            const float cutoff = s8[3] / 127.0f;
            const float toCenter[3] = { worldCenter[0] - cameraPos[0], worldCenter[1] - cameraPos[1],
                                        worldCenter[2] - cameraPos[2] };
            const float along = (toCenter[0] * axis[0] + toCenter[1] * axis[1] + toCenter[2] * axis[2]) / axisLength;
            return along >= cutoff * Distance(worldCenter, cameraPos) + worldRadius;
        }

        bool IsUniformScale(const float model[16])
        {
            const float sx = RowLength(model, 0);
            const float sy = RowLength(model, 1);
            const float sz = RowLength(model, 2);
            return (std::max)(sx, (std::max)(sy, sz)) <= (std::min)(sx, (std::min)(sy, sz)) * 1.01f;
        }

#if defined(_DEBUG)
        // One-shot check of IsClusterSelected against hand-made cases (identity model, camera at
        // the origin, only the near plane z >= 1 active).
        void SelfTestClusterSelection()
        {
            std::vector<GpuGroupDesc> groups(2);
            groups[0] = { { 0.0f, 0.0f, 5.0f }, 1.0f, FLT_MAX, 0u, 0u, 1u }; // terminal: always coarse enough
            groups[1] = { { 0.0f, 0.0f, 5.0f }, 1.0f, 1e-6f, 0u, 0u, 1u };   // refined far below a pixel
            GpuClusterDesc cluster{};
            cluster.group = 0u;
            cluster.refinedGroup = kInvalidIndex;
            cluster.boundsCenter[2] = 5.0f;
            cluster.boundsRadius = 1.0f;
            cluster.coneAxisCutoffS8 = 127u << 24; // cannot cull

            const float identity[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
            float planes[6][4] = {};
            for (auto& plane : planes) {
                plane[3] = 1.0f; // always inside
            }
            planes[4][2] = 1.0f;
            planes[4][3] = -1.0f; // z >= 1
            ClusterVertexView view{};
            view.lodThresholdPx = 1.0f;
            view.projScale = 500.0f;

            const bool front = ClusterVertexRaster::IsClusterSelected(cluster, groups, identity, 1.0f, false, planes, view);
            cluster.boundsCenter[2] = -5.0f;
            const bool behind = ClusterVertexRaster::IsClusterSelected(cluster, groups, identity, 1.0f, false, planes, view);
            cluster.boundsCenter[2] = 5.0f;
            cluster.refinedGroup = 1u; // the finer level is already below the threshold: draw this one
            const bool cut = ClusterVertexRaster::IsClusterSelected(cluster, groups, identity, 1.0f, false, planes, view);
            cluster.group = 1u;        // this cluster itself is finer than needed: skip
            cluster.refinedGroup = kInvalidIndex;
            const bool tooFine = ClusterVertexRaster::IsClusterSelected(cluster, groups, identity, 1.0f, false, planes, view);

            assert(front && !behind && cut && !tooFine);
            DebugLog((front && !behind && cut && !tooFine) ? "ClusterVertexRaster selftest: pass\n"
                                                           : "ClusterVertexRaster selftest: FAIL\n");
        }
#endif
    }

    ClusterVertexRaster::~ClusterVertexRaster()
    {
        Release();
    }

    bool ClusterVertexRaster::Initialize(GraphicsDevice& device, uint32_t frameCount)
    {
        Release();
        if (frameCount == 0) {
            DebugLog("ClusterVertexRaster::Initialize: frameCount must be greater than zero.\n");
            return false;
        }
        m_device = &device;
        // The device keeps what it creates, so a retry on the same device reuses what already exists.
        if (m_pipelineDevice != &device) {
            m_pipelineDevice = &device;
            m_graphicsLayout = {};
            m_graphicsRootSignature = nullptr;
            for (auto& pso : m_gbufferPso) {
                pso = nullptr;
            }
            m_cullLayout = {};
            m_cullRootSignature = nullptr;
            m_cullPso = nullptr;
        }
        if (!CreatePipelines()) {
            DebugLog("ClusterVertexRaster::Initialize: pipeline creation failed; render.vgraster cpu|compute disabled.\n");
            Release();
            return false;
        }
        CreateWorkGraph();
        m_slots.resize(frameCount);
#if defined(_DEBUG)
        SelfTestClusterSelection();
#endif
        m_valid = true;
        return true;
    }

    void ClusterVertexRaster::Release()
    {
        for (FrameSlot& slot : m_slots) {
            DestroyBuffer(slot.upload);
            DestroyBuffer(slot.gpuList);
            DestroyBuffer(slot.args);
            for (const RhiBufferHandle& handle : slot.retired) {
                if (m_device && handle.IsValid()) {
                    m_device->DestroyRhiResource(handle);
                }
            }
        }
        m_slots.clear();
        m_cpuVisible.clear();
        m_drawSignature.Reset();
        m_workGraph.Reset();
        m_workGraphProgram = {};
        m_workGraphEntry = 0;
        if (m_device && m_workGraphBacking.IsValid()) {
            m_device->DestroyRhiResource(m_workGraphBacking);
        }
        m_workGraphBacking = {};
        m_workGraphBackingResource = nullptr;
        m_workGraphBackingBytes = 0;
        m_workGraphNeedsInit = true;
        m_workGraphFallbackLogged = false;
        m_current = nullptr;
        m_loggedMode = ClusterRasterMode::MeshShader;
        m_valid = false;
        m_device = nullptr;
    }

    bool ClusterVertexRaster::CreatePipelines()
    {
        ID3D12Device* dev = m_device ? m_device->GetDevice() : nullptr;
        if (!dev) return false;

        // Built through IRhiDevice; the device owns the root signatures and PSOs, this class borrows them
        // and reuses them when Initialize runs again on the same device. CreateRhiPipelineLayout makes
        // one root parameter per binding, in binding order. The command signature and the work graph
        // stay D3D12 (no IRhiDevice equivalent yet).
        const auto createLayout = [&](const RhiPipelineLayoutDesc& desc, RhiPipelineLayoutHandle& outLayout,
                                      ID3D12RootSignature*& outBorrowed, const char* what) {
            if (outBorrowed) {
                return true;
            }
            outLayout = m_device->CreateRhiPipelineLayout(desc);
            const RhiPipelineLayoutHandle bindable =
                outLayout.IsValid() ? m_device->GetBindablePipelineLayoutHandle(outLayout) : RhiPipelineLayoutHandle{};
            if (!bindable.IsValid()) {
                DebugLog((std::string("ClusterVertexRaster: CreateRhiPipelineLayout failed: ") + what + "\n").c_str());
                return false;
            }
            outBorrowed = reinterpret_cast<ID3D12RootSignature*>(static_cast<uintptr_t>(bindable.id));
            return true;
        };
        const auto borrowPipeline = [&](RhiPipelineHandle pipeline, ID3D12PipelineState*& outBorrowed, const char* what) {
            const RhiPipelineHandle bindable =
                pipeline.IsValid() ? m_device->GetBindablePipelineHandle(pipeline) : RhiPipelineHandle{};
            if (!bindable.IsValid()) {
                DebugLog((std::string("ClusterVertexRaster: pipeline creation failed: ") + what + "\n").c_str());
                return false;
            }
            outBorrowed = reinterpret_cast<ID3D12PipelineState*>(static_cast<uintptr_t>(bindable.id));
            return true;
        };

        // Graphics root signature: the mesh-shader GBuffer layout (RenderPipelineStateCacheMeshShader.cpp)
        // with the cluster buffers visible to the vertex shader and [13] t10 = visible list.
        // Root cost: 55 dwords of the mesh-shader layout + 2 = 57 <= 64.
        RhiBindingRangeDesc params[14]{};
        const auto rootView = [&](int i, RhiBindingType type, uint32_t reg, RhiShaderStageFlags vis) {
            params[i].type = type;
            params[i].baseRegister = reg;
            params[i].visibility = vis;
            params[i].inlineRootDescriptor = true;
            params[i].bufferResource = true;
        };
        rootView(0, RhiBindingType::ShaderResource, 0, RhiShaderStageFlags::All);     // t0 clusters
        rootView(1, RhiBindingType::ShaderResource, 1, RhiShaderStageFlags::Vertex);  // t1 vertices
        rootView(2, RhiBindingType::ShaderResource, 2, RhiShaderStageFlags::Vertex);  // t2 cluster vertex ids
        params[3].type = RhiBindingType::RootConstants;                               // b1 DrawCB
        params[3].baseRegister = 1;
        params[3].rootConstantCount = 36;
        rootView(4, RhiBindingType::ConstantBuffer, 0, RhiShaderStageFlags::All);     // b0 CameraCB
        rootView(5, RhiBindingType::ConstantBuffer, 2, RhiShaderStageFlags::Pixel);   // b2 MaterialCB
        const uint32_t tableRegisters[5] = { 3, 4, 5, 8, 9 }; // albedo, occlusion, normal, emissive, face shadow
        const int tableParams[5] = { 6, 7, 8, 11, 12 };
        for (int i = 0; i < 5; ++i) {
            RhiBindingRangeDesc& p = params[tableParams[i]];
            p.type = RhiBindingType::ShaderResource;
            p.baseRegister = tableRegisters[i];
            p.visibility = RhiShaderStageFlags::Pixel;
        }
        rootView(9, RhiBindingType::ShaderResource, 6, RhiShaderStageFlags::Vertex);  // t6 cluster triangles
        rootView(10, RhiBindingType::ShaderResource, 7, RhiShaderStageFlags::All);    // t7 groups (bound, unused by VS)
        rootView(13, RhiBindingType::ShaderResource, 10, RhiShaderStageFlags::Vertex); // t10 visible list

        // s0: MakeLinearWrapSampler (8x anisotropic, wrap, whole mip chain, pixel shader).
        RhiStaticSamplerDesc sampler{};
        sampler.maxAnisotropy = 8;
        sampler.maxLod = RHI_SAMPLER_LOD_UNCLAMPED;
        RhiPipelineLayoutDesc graphicsLayoutDesc{};
        graphicsLayoutDesc.bindings = params;
        graphicsLayoutDesc.bindingCount = 14;
        graphicsLayoutDesc.staticSamplers = &sampler;
        graphicsLayoutDesc.staticSamplerCount = 1;
        graphicsLayoutDesc.allowInputAssembler = false;
        if (!createLayout(graphicsLayoutDesc, m_graphicsLayout, m_graphicsRootSignature, "graphics")) return false;

        // Compute: [0] b0 CullCB, [1] t0 clusters, [2] t1 groups, [3] t2 items, [4] u0 visible, [5] u1 args.
        RhiBindingRangeDesc cullParams[6]{};
        const RhiBindingType cullTypes[6] = {
            RhiBindingType::ConstantBuffer, RhiBindingType::ShaderResource, RhiBindingType::ShaderResource,
            RhiBindingType::ShaderResource, RhiBindingType::UnorderedAccess, RhiBindingType::UnorderedAccess };
        const uint32_t cullRegisters[6] = { 0, 0, 1, 2, 0, 1 };
        for (int i = 0; i < 6; ++i) {
            cullParams[i].type = cullTypes[i];
            cullParams[i].baseRegister = cullRegisters[i];
            cullParams[i].inlineRootDescriptor = true;
            cullParams[i].bufferResource = true;
        }
        RhiPipelineLayoutDesc cullLayoutDesc{};
        cullLayoutDesc.bindings = cullParams;
        cullLayoutDesc.bindingCount = 6;
        cullLayoutDesc.allowInputAssembler = false;
        if (!createLayout(cullLayoutDesc, m_cullLayout, m_cullRootSignature, "cull")) return false;

        if (!m_gbufferPso[0] || !m_gbufferPso[1] || !m_gbufferPso[2] || !m_cullPso) {
            const std::string sm = ShaderCompilationService::ResolveEffectiveShaderModel(dev, "6_6");
            std::vector<uint8_t> vsBytecode, psBytecode, csBytecode;
            if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc(
                    "ClusterVertexVS", L"Raster/Geometry/MeshShader/ClusterVertex_VS.hlsl", "VSMain",
                    ("vs_" + sm).c_str(), vsBytecode) ||
                !ShaderCompilationService::GetOrCompileShaderBytecodeDxc(
                    "ClusterVertexPS", L"Raster/Geometry/MeshShader/MeshShaderGBuffer_PS.hlsl", "PSMain",
                    ("ps_" + sm).c_str(), psBytecode) ||
                !ShaderCompilationService::GetOrCompileShaderBytecodeDxc(
                    "ClusterVertexCull", L"Raster/Geometry/MeshShader/ClusterVertexCull_CS.hlsl", "CSMain",
                    ("cs_" + sm).c_str(), csBytecode)) {
                DebugLog("ClusterVertexRaster: shader compilation failed.\n");
                return false;
            }

            // Same fixed-function state as the mesh-shader GBuffer PSO (RenderPipelineStateCacheMeshShader.cpp):
            // no blending, reverse-Z GreaterEqual with depth writes, the five GBuffer targets and D32.
            RhiShaderModuleDesc shaders[2]{};
            shaders[0].bytecode = vsBytecode.data();
            shaders[0].bytecodeSize = vsBytecode.size();
            shaders[0].entryPoint = "VSMain";
            shaders[0].stage = RhiShaderStageFlags::Vertex;
            shaders[1].bytecode = psBytecode.data();
            shaders[1].bytecodeSize = psBytecode.size();
            shaders[1].entryPoint = "PSMain";
            shaders[1].stage = RhiShaderStageFlags::Pixel;
            const RhiFormat gbufferFormats[5] = {
                RhiFormat::R8G8B8A8UNormSrgb,  // GBufferAlbedo
                RhiFormat::R16G16B16A16Float,  // GBufferNormal
                RhiFormat::R8G8B8A8UNorm,      // GBufferMaterial
                RhiFormat::R16G16B16A16Float,  // GBufferEmissive
                RhiFormat::R8G8B8A8UNorm,      // GBufferSpecularWorkflow
            };
            RhiGraphicsPipelineDesc pso{};
            pso.layout = m_graphicsLayout;
            pso.shaders = shaders;
            pso.shaderCount = 2;
            pso.depthStencil.depthCompare = RhiCompareOp::GreaterEqual; // reverse-Z
            pso.colorFormats = gbufferFormats;
            pso.colorFormatCount = 5;
            pso.depthStencilFormat = RhiFormat::D32Float;
            const RhiCullMode cullModes[3] = { RhiCullMode::None, RhiCullMode::Back, RhiCullMode::Front };
            const char* cullNames[3] = { "gbuffer (cull none)", "gbuffer (cull back)", "gbuffer (cull front)" };
            for (int i = 0; i < 3; ++i) {
                if (m_gbufferPso[i]) continue;
                pso.raster.cullMode = cullModes[i];
                if (!borrowPipeline(m_device->CreateRhiGraphicsPipeline(pso), m_gbufferPso[i], cullNames[i])) return false;
            }

            if (!m_cullPso) {
                RhiComputePipelineDesc cullPso{};
                cullPso.layout = m_cullLayout;
                cullPso.shader.bytecode = csBytecode.data();
                cullPso.shader.bytecodeSize = csBytecode.size();
                cullPso.shader.entryPoint = "CSMain";
                cullPso.shader.stage = RhiShaderStageFlags::Compute;
                if (!borrowPipeline(m_device->CreateRhiComputePipeline(cullPso), m_cullPso, "cull")) return false;
            }
        }

        D3D12_INDIRECT_ARGUMENT_DESC argDesc{};
        argDesc.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW;
        D3D12_COMMAND_SIGNATURE_DESC sigDesc{};
        sigDesc.ByteStride = sizeof(D3D12_DRAW_ARGUMENTS);
        sigDesc.NumArgumentDescs = 1;
        sigDesc.pArgumentDescs = &argDesc;
        if (FAILED(dev->CreateCommandSignature(&sigDesc, nullptr, IID_PPV_ARGS(m_drawSignature.ReleaseAndGetAddressOf())))) {
            DebugLog("ClusterVertexRaster: CreateCommandSignature (Draw) failed.\n");
            return false;
        }
        return true;
    }

    void ClusterVertexRaster::CreateWorkGraph()
    {
        // ClusterVertexCull_WG.hlsl as an executable state object: DXIL library + the cull root
        // signature as the global one + a work graph of all its nodes (entry: ItemNode).
        const auto fail = [](const std::string& why) {
            DebugLog(("ClusterVertexRaster: work graph unavailable (" + why +
                      "); render.vgraster workgraph runs the compute shader.\n").c_str());
        };
        ID3D12Device* dev = m_device->GetDevice();
        D3D12_FEATURE_DATA_D3D12_OPTIONS21 options21{};
        if (FAILED(dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS21, &options21, sizeof(options21))) ||
            options21.WorkGraphsTier == D3D12_WORK_GRAPHS_TIER_NOT_SUPPORTED) {
            fail("D3D12_OPTIONS21 WorkGraphsTier not supported");
            return;
        }
        if (ShaderCompilationService::ResolveEffectiveShaderModel(dev, "6_8") != "6_8") {
            fail("shader model 6.8 not supported");
            return;
        }
        ComPtr<ID3D12Device5> dev5;
        if (FAILED(dev->QueryInterface(IID_PPV_ARGS(dev5.GetAddressOf())))) {
            fail("no ID3D12Device5");
            return;
        }
        std::vector<uint8_t> library;
        if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc(
                "ClusterVertexCullWG", L"Raster/Geometry/MeshShader/ClusterVertexCull_WG.hlsl", "", "lib_6_8", library)) {
            fail("lib_6_8 compile failed");
            return;
        }

        D3D12_DXIL_LIBRARY_DESC libraryDesc{};
        libraryDesc.DXILLibrary = { library.data(), library.size() }; // no export list: all nodes
        D3D12_GLOBAL_ROOT_SIGNATURE globalRootSignature{ m_cullRootSignature };
        D3D12_WORK_GRAPH_DESC graphDesc{};
        graphDesc.ProgramName = kWorkGraphName;
        graphDesc.Flags = D3D12_WORK_GRAPH_FLAG_INCLUDE_ALL_AVAILABLE_NODES;
        const D3D12_STATE_SUBOBJECT subobjects[3] = {
            { D3D12_STATE_SUBOBJECT_TYPE_DXIL_LIBRARY, &libraryDesc },
            { D3D12_STATE_SUBOBJECT_TYPE_GLOBAL_ROOT_SIGNATURE, &globalRootSignature },
            { D3D12_STATE_SUBOBJECT_TYPE_WORK_GRAPH, &graphDesc },
        };
        D3D12_STATE_OBJECT_DESC stateObjectDesc{};
        stateObjectDesc.Type = D3D12_STATE_OBJECT_TYPE_EXECUTABLE;
        stateObjectDesc.NumSubobjects = _countof(subobjects);
        stateObjectDesc.pSubobjects = subobjects;
        ComPtr<ID3D12StateObject> stateObject;
        const HRESULT hr = dev5->CreateStateObject(&stateObjectDesc, IID_PPV_ARGS(stateObject.GetAddressOf()));
        if (FAILED(hr)) {
            char hex[16];
            std::snprintf(hex, sizeof(hex), "0x%08lX", static_cast<unsigned long>(hr));
            fail(std::string("CreateStateObject failed hr=") + hex);
            return;
        }
        ComPtr<ID3D12StateObjectProperties1> properties;
        ComPtr<ID3D12WorkGraphProperties> graphProperties;
        if (FAILED(stateObject.As(&properties)) || FAILED(stateObject.As(&graphProperties))) {
            fail("no ID3D12StateObjectProperties1 / ID3D12WorkGraphProperties");
            return;
        }
        const UINT graphIndex = graphProperties->GetWorkGraphIndex(kWorkGraphName);
        const UINT entry = graphIndex == UINT_MAX ? UINT_MAX
                         : graphProperties->GetEntrypointIndex(graphIndex, D3D12_NODE_ID{ L"ItemNode", 0 });
        if (entry == UINT_MAX) {
            fail("graph or entry node ItemNode not found");
            return;
        }
        D3D12_WORK_GRAPH_MEMORY_REQUIREMENTS memory{};
        graphProperties->GetWorkGraphMemoryRequirements(graphIndex, &memory);

        // MaxSizeInBytes is the size the driver runs fastest with; it is also a valid size
        // (MinSizeInBytes + n * SizeGranularityInBytes).
        if (memory.MaxSizeInBytes != 0) {
            RhiBufferDesc desc{};
            desc.sizeInBytes = memory.MaxSizeInBytes;
            desc.strideInBytes = 4u;
            desc.usage = RhiBufferUsageFlags::Structured | RhiBufferUsageFlags::UnorderedAccess;
            desc.memoryUsage = RhiMemoryUsage::GpuOnly;
            desc.initialState = RhiResourceState::UnorderedAccess;
            m_workGraphBacking = m_device->CreateRhiBuffer(desc);
            m_workGraphBackingResource = m_device->GetD3D12CompatibilityResource(m_workGraphBacking);
            if (!m_workGraphBackingResource || !m_workGraphBackingResource->IsValid()) {
                if (m_workGraphBacking.IsValid()) {
                    m_device->DestroyRhiResource(m_workGraphBacking);
                }
                m_workGraphBacking = {};
                m_workGraphBackingResource = nullptr;
                fail("backing memory allocation failed (" + std::to_string(memory.MaxSizeInBytes) + " bytes)");
                return;
            }
            m_workGraphBackingBytes = memory.MaxSizeInBytes;
        }
        m_workGraphProgram = properties->GetProgramIdentifier(kWorkGraphName);
        m_workGraphEntry = entry;
        m_workGraphNeedsInit = true;
        m_workGraph = stateObject;
        DebugLog(("ClusterVertexRaster: work graph created tier=" + std::to_string(options21.WorkGraphsTier) +
                  " backing=" + std::to_string(memory.MaxSizeInBytes) + " bytes (min " +
                  std::to_string(memory.MinSizeInBytes) + ") entry=" + std::to_string(entry) + "\n").c_str());
    }

    void ClusterVertexRaster::DestroyBuffer(Buffer& buffer)
    {
        if (buffer.mapped && buffer.resource) {
            buffer.resource->Unmap(0, nullptr);
        }
        if (m_device && buffer.handle.IsValid()) {
            m_device->DestroyRhiResource(buffer.handle);
        }
        buffer = Buffer{};
    }

    uint64_t ClusterVertexRaster::Allocate(FrameSlot& slot, Buffer& buffer, uint64_t bytes, bool upload)
    {
        const uint64_t offset = (buffer.cursor + kAllocAlignment - 1u) / kAllocAlignment * kAllocAlignment;
        if (buffer.resource && offset + bytes <= buffer.capacity) {
            buffer.cursor = offset + bytes;
            return offset;
        }

        // Grow by doubling. Commands already recorded this frame may still read the old buffer,
        // so it is only retired here and destroyed once the slot's fence has passed. The cursor
        // carries over, so offsets handed out earlier in the frame stay unique.
        uint64_t capacity = buffer.capacity != 0 ? buffer.capacity
                          : upload ? kInitialUploadBytes : (&buffer == &slot.args ? kInitialArgsBytes : kInitialListBytes);
        while (capacity < offset + bytes) {
            capacity *= 2u;
        }

        RhiBufferDesc desc{};
        desc.sizeInBytes = capacity;
        desc.strideInBytes = 4u;
        if (upload) {
            desc.usage = RhiBufferUsageFlags::Structured | RhiBufferUsageFlags::ShaderResource | RhiBufferUsageFlags::Constant;
            desc.memoryUsage = RhiMemoryUsage::CpuToGpu;
            desc.initialState = RhiResourceState::ShaderResource;
        } else {
            desc.usage = RhiBufferUsageFlags::Structured | RhiBufferUsageFlags::ShaderResource | RhiBufferUsageFlags::UnorderedAccess;
            desc.memoryUsage = RhiMemoryUsage::GpuOnly;
            desc.initialState = RhiResourceState::UnorderedAccess;
        }
        Buffer grown{};
        grown.handle = m_device->CreateRhiBuffer(desc);
        grown.resource = m_device->GetD3D12CompatibilityResource(grown.handle);
        grown.capacity = capacity;
        grown.state = upload ? D3D12_RESOURCE_STATE_GENERIC_READ : D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        if (!grown.resource || !grown.resource->IsValid()) {
            if (grown.handle.IsValid()) {
                m_device->DestroyRhiResource(grown.handle);
            }
            DebugLog("ClusterVertexRaster: buffer allocation failed.\n");
            return UINT64_MAX;
        }
        if (upload) {
            const D3D12_RANGE emptyRange{ 0, 0 };
            void* mapped = nullptr;
            if (FAILED(grown.resource->Map(0, &emptyRange, &mapped)) || !mapped) {
                m_device->DestroyRhiResource(grown.handle);
                DebugLog("ClusterVertexRaster: upload buffer Map failed.\n");
                return UINT64_MAX;
            }
            grown.mapped = static_cast<uint8_t*>(mapped);
        }

        const char* kind = upload ? "upload" : (&buffer == &slot.args ? "args" : "list");
        DebugLog(("ClusterVertexRaster: " + std::string(buffer.handle.IsValid() ? "grow " : "create ") + kind +
                  " buffer slot=" + std::to_string(&slot - m_slots.data()) + " " + std::to_string(buffer.capacity) +
                  " -> " + std::to_string(capacity) + " bytes\n").c_str());
        if (buffer.handle.IsValid()) {
            if (buffer.mapped) {
                buffer.resource->Unmap(0, nullptr);
            }
            slot.retired.push_back(buffer.handle);
        }
        grown.cursor = offset + bytes;
        buffer = grown;
        return offset;
    }

    void ClusterVertexRaster::Transition(CommandList& cmdList, Buffer& buffer, D3D12_RESOURCE_STATES state)
    {
        if (buffer.state == state) {
            return;
        }
        const D3D12_RESOURCE_BARRIER barrier = CD3DX12_RESOURCE_BARRIER::Transition(buffer.resource->Get(), buffer.state, state);
        cmdList->ResourceBarrier(1, &barrier);
        buffer.state = state;
    }

    bool ClusterVertexRaster::IsClusterSelected(const GpuClusterDesc& cluster, const std::vector<GpuGroupDesc>& groups,
                                                const float model[16], float worldScale, bool coneCull,
                                                const float frustumPlanes[6][4], const ClusterVertexView& view)
    {
        if (cluster.group >= groups.size()) {
            return false;
        }
        // LOD cut (MeshShader_AS.hlsl): this cluster's group is coarse enough to be visible as an
        // error and the group it was simplified from is not.
        if (GroupScreenErrorPx(groups[cluster.group], model, worldScale, view) <= view.lodThresholdPx) {
            return false;
        }
        if (cluster.refinedGroup != kInvalidIndex && cluster.refinedGroup < groups.size() &&
            GroupScreenErrorPx(groups[cluster.refinedGroup], model, worldScale, view) > view.lodThresholdPx) {
            return false;
        }

        float worldCenter[3];
        TransformPoint(cluster.boundsCenter, model, worldCenter);
        const float worldRadius = cluster.boundsRadius * worldScale;
        for (int i = 0; i < 6; ++i) {
            const float* p = frustumPlanes[i];
            if (p[0] * worldCenter[0] + p[1] * worldCenter[1] + p[2] * worldCenter[2] + p[3] < -worldRadius) {
                return false;
            }
        }
        return !(coneCull && IsClusterBackfacing(cluster.coneAxisCutoffS8, worldCenter, worldRadius, model, view.cameraPos));
    }

    bool ClusterVertexRaster::Select(ClusterRasterMode mode, CommandList& cmdList, uint32_t frameIndex, uint64_t fenceValue,
                                     const ClusterDagGpuBuffer& clusters, const ClusterVertexView& view,
                                     const std::vector<ClusterVertexItem>& items, std::vector<Selection>& outSelection)
    {
        outSelection.assign(items.size(), Selection{});
        m_current = nullptr;
        if (!m_valid || mode == ClusterRasterMode::MeshShader || frameIndex >= m_slots.size() || !view.viewProjection) {
            return false;
        }

        FrameSlot& slot = m_slots[frameIndex];
        if (slot.fenceValue != fenceValue) {
            // The frame coordinator waited for this frame index's previous fence before recording,
            // so nothing on the GPU still reads the slot's buffers.
            for (const RhiBufferHandle& handle : slot.retired) {
                m_device->DestroyRhiResource(handle);
            }
            slot.retired.clear();
            slot.upload.cursor = 0;
            slot.gpuList.cursor = 0;
            slot.args.cursor = 0;
            slot.fenceValue = fenceValue;
        }
        m_mode = mode;
        if (items.empty()) {
            return false;
        }

        if (mode == ClusterRasterMode::Cpu) {
            const std::vector<GpuClusterDesc>& clusterDescs = clusters.GetClusters();
            const std::vector<GpuGroupDesc>& groups = clusters.GetGroups();
            const Culling::FrustumPlanes frustum = Culling::ExtractFrustumPlanes(view.viewProjection);
            // Jobs are (item, range of up to CPU_CHUNK clusters), so one huge mesh is still spread
            // over the workers. Chunks of an item are consecutive, which keeps its list in order.
            constexpr uint32_t CPU_CHUNK = 1024u;
            struct Chunk { uint32_t item; uint32_t begin; uint32_t end; };
            std::vector<Chunk> chunks;
            for (uint32_t i = 0; i < static_cast<uint32_t>(items.size()); ++i) {
                const ClusterVertexItem& item = items[i];
                const uint32_t end = (std::min)(item.clusterOffset + item.clusterCount, static_cast<uint32_t>(clusterDescs.size()));
                for (uint32_t begin = item.clusterOffset; begin < end; begin += CPU_CHUNK) {
                    chunks.push_back({ i, begin, (std::min)(begin + CPU_CHUNK, end) });
                }
            }
            if (m_cpuVisible.size() < chunks.size()) {
                m_cpuVisible.resize(chunks.size());
            }
            const auto selectChunk = [&](uint32_t k) {
                const Chunk& chunk = chunks[k];
                const ClusterVertexItem& item = items[chunk.item];
                std::vector<uint32_t>& visible = m_cpuVisible[k];
                visible.clear();
                const float worldScale = (std::max)(RowLength(item.model, 0), (std::max)(RowLength(item.model, 1), RowLength(item.model, 2)));
                const bool coneCull = item.coneCull && IsUniformScale(item.model);
                for (uint32_t c = chunk.begin; c < chunk.end; ++c) {
                    if (IsClusterSelected(clusterDescs[c], groups, item.model, worldScale, coneCull, frustum.planes, view)) {
                        visible.push_back(c);
                    }
                }
            };

            // ParallelFor with no workers would wait forever, so that case (and a single chunk) runs inline.
            const uint32_t chunkCount = static_cast<uint32_t>(chunks.size());
            if (JobSystem::GetWorkerCount() == 0u || chunkCount <= 1u) {
                for (uint32_t k = 0; k < chunkCount; ++k) {
                    selectChunk(k);
                }
            } else {
                JobSystem::ParallelFor(chunkCount, [&](uint32_t k) { selectChunk(k); });
            }

            uint64_t total = 0;
            for (uint32_t k = 0; k < chunkCount; ++k) {
                Selection& selection = outSelection[chunks[k].item];
                if (selection.visibleCount == 0u) {
                    selection.visibleBase = static_cast<uint32_t>(total);
                }
                selection.visibleCount += static_cast<uint32_t>(m_cpuVisible[k].size());
                total += m_cpuVisible[k].size();
            }
            const uint64_t offset = Allocate(slot, slot.upload, (std::max)(total, 1ull) * sizeof(uint32_t), true);
            if (offset == UINT64_MAX) {
                return false;
            }
            uint32_t* dst = reinterpret_cast<uint32_t*>(slot.upload.mapped + offset);
            uint64_t written = 0;
            for (uint32_t k = 0; k < chunkCount; ++k) {
                if (!m_cpuVisible[k].empty()) {
                    std::memcpy(dst + written, m_cpuVisible[k].data(), m_cpuVisible[k].size() * sizeof(uint32_t));
                    written += m_cpuVisible[k].size();
                }
            }
            m_listVA = slot.upload.resource->GetGPUVirtualAddress() + offset;
            m_current = &slot;
            if (m_loggedMode != mode) {
                m_loggedMode = mode;
                DebugLog(("ClusterVertexRaster: first cpu select frameIndex=" + std::to_string(frameIndex) +
                          " items=" + std::to_string(items.size()) + " chunks=" + std::to_string(chunkCount) +
                          " visible=" + std::to_string(total) + "\n").c_str());
            }
            return true;
        }

        // Compute / work graph: each item owns clusterCount entries of the list (prefix sum), so
        // the shader cannot overflow it; the args buffer gets one D3D12_DRAW_ARGUMENTS per item.
        ComPtr<ID3D12GraphicsCommandList10> cmdList10;
        if (mode == ClusterRasterMode::WorkGraph && m_workGraph &&
            FAILED(cmdList.Get()->QueryInterface(IID_PPV_ARGS(cmdList10.GetAddressOf())))) {
            cmdList10.Reset();
        }
        const bool useWorkGraph = cmdList10 != nullptr;
        if (mode == ClusterRasterMode::WorkGraph && !useWorkGraph && !m_workGraphFallbackLogged) {
            m_workGraphFallbackLogged = true;
            DebugLog(m_workGraph ? "ClusterVertexRaster: workgraph select falls back to compute (no ID3D12GraphicsCommandList10).\n"
                                 : "ClusterVertexRaster: workgraph select falls back to compute (no work graph).\n");
        }
        uint64_t total = 0;
        for (size_t i = 0; i < items.size(); ++i) {
            outSelection[i].visibleBase = static_cast<uint32_t>(total);
            total += items[i].clusterCount;
        }
        if (total > UINT32_MAX) {
            DebugLog("ClusterVertexRaster: too many clusters for one view.\n");
            return false;
        }
        if (useWorkGraph && items.size() > static_cast<size_t>(kWorkGraphMaxGrid) * kWorkGraphGroupSize) {
            DebugLog("ClusterVertexRaster: too many items for the work graph entry grid.\n");
            return false;
        }
        const uint64_t cbOffset = Allocate(slot, slot.upload, sizeof(CullCBData), true);
        const uint64_t itemOffset = cbOffset == UINT64_MAX ? UINT64_MAX
                                  : Allocate(slot, slot.upload, items.size() * sizeof(ItemRecord), true);
        const uint64_t listOffset = itemOffset == UINT64_MAX ? UINT64_MAX
                                  : Allocate(slot, slot.gpuList, (std::max)(total, 1ull) * sizeof(uint32_t), false);
        const uint64_t argsOffset = listOffset == UINT64_MAX ? UINT64_MAX
                                  : Allocate(slot, slot.args, items.size() * sizeof(D3D12_DRAW_ARGUMENTS), false);
        // Work graph: the (vertex count, 0, 0, 0) args the ClusterChunk nodes add their survivors to.
        const uint64_t argsBytes = items.size() * sizeof(D3D12_DRAW_ARGUMENTS);
        const uint64_t initArgsOffset = argsOffset == UINT64_MAX || !useWorkGraph ? argsOffset
                                      : Allocate(slot, slot.upload, argsBytes, true);
        if (argsOffset == UINT64_MAX || initArgsOffset == UINT64_MAX) {
            return false;
        }

        // The StructuredBuffer<uint> root UAV/SRV is addressed from the allocation, so the
        // per-item visibleBase stays relative to it.
        ItemRecord* records = reinterpret_cast<ItemRecord*>(slot.upload.mapped + itemOffset);
        for (size_t i = 0; i < items.size(); ++i) {
            ItemRecord record{};
            std::memcpy(record.model, items[i].model, sizeof(record.model));
            record.clusterOffset = items[i].clusterOffset;
            record.clusterCount = items[i].clusterCount;
            record.visibleBase = outSelection[i].visibleBase;
            record.coneCull = items[i].coneCull ? 1u : 0u;
            records[i] = record;
        }
        const uint32_t itemCount = static_cast<uint32_t>(items.size());
        const uint32_t groupsX = (std::min)(itemCount, kCullGroupsX);
        CullCBData cb{};
        std::memcpy(cb.viewProj, view.viewProjection, sizeof(cb.viewProj));
        std::memcpy(cb.cameraPos, view.cameraPos, sizeof(cb.cameraPos));
        cb.lodThresholdPx = view.lodThresholdPx;
        cb.projScale = view.projScale;
        cb.zNear = view.zNear;
        cb.itemCount = itemCount;
        cb.groupsX = groupsX;
        std::memcpy(slot.upload.mapped + cbOffset, &cb, sizeof(cb));

        if (useWorkGraph) {
            D3D12_DRAW_ARGUMENTS* initArgs = reinterpret_cast<D3D12_DRAW_ARGUMENTS*>(slot.upload.mapped + initArgsOffset);
            for (size_t i = 0; i < items.size(); ++i) {
                initArgs[i] = D3D12_DRAW_ARGUMENTS{ kClusterMaxTriangles * 3u, 0u, 0u, 0u };
            }
            Transition(cmdList, slot.args, D3D12_RESOURCE_STATE_COPY_DEST);
            cmdList->CopyBufferRegion(slot.args.resource->Get(), argsOffset, slot.upload.resource->Get(), initArgsOffset, argsBytes);
        }
        Transition(cmdList, slot.gpuList, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        Transition(cmdList, slot.args, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

        const D3D12_GPU_VIRTUAL_ADDRESS uploadVA = slot.upload.resource->GetGPUVirtualAddress();
        m_listVA = slot.gpuList.resource->GetGPUVirtualAddress() + listOffset;
        m_argsOffset = argsOffset;
        cmdList->SetComputeRootSignature(m_cullRootSignature);
        if (!useWorkGraph) {
            cmdList->SetPipelineState(m_cullPso);
        }
        cmdList->SetComputeRootConstantBufferView(0, uploadVA + cbOffset);
        cmdList->SetComputeRootShaderResourceView(1, clusters.GetClusterDescGpuVA());
        cmdList->SetComputeRootShaderResourceView(2, clusters.GetGroupDescGpuVA());
        cmdList->SetComputeRootShaderResourceView(3, uploadVA + itemOffset);
        cmdList->SetComputeRootUnorderedAccessView(4, m_listVA);
        cmdList->SetComputeRootUnorderedAccessView(5, slot.args.resource->GetGPUVirtualAddress() + argsOffset);
        const uint32_t launchGroups = (itemCount + kWorkGraphGroupSize - 1u) / kWorkGraphGroupSize;
        if (useWorkGraph) {
            // Another view of this frame may have dispatched the graph with the same backing memory.
            if (m_workGraphBackingResource) {
                const D3D12_RESOURCE_BARRIER barrier = CD3DX12_RESOURCE_BARRIER::UAV(m_workGraphBackingResource->Get());
                cmdList->ResourceBarrier(1, &barrier);
            }
            D3D12_SET_PROGRAM_DESC program{};
            program.Type = D3D12_PROGRAM_TYPE_WORK_GRAPH;
            program.WorkGraph.ProgramIdentifier = m_workGraphProgram;
            program.WorkGraph.Flags = m_workGraphNeedsInit ? D3D12_SET_WORK_GRAPH_FLAG_INITIALIZE : D3D12_SET_WORK_GRAPH_FLAG_NONE;
            if (m_workGraphBackingResource) {
                program.WorkGraph.BackingMemory = { m_workGraphBackingResource->GetGPUVirtualAddress(), m_workGraphBackingBytes };
            }
            cmdList10->SetProgram(&program);
            m_workGraphNeedsInit = false;

            // One CPU record for ItemNode: its SV_DispatchGrid (one thread per item).
            D3D12_DISPATCH_GRAPH_DESC graph{};
            graph.Mode = D3D12_DISPATCH_MODE_NODE_CPU_INPUT;
            graph.NodeCPUInput.EntrypointIndex = m_workGraphEntry;
            graph.NodeCPUInput.NumRecords = 1;
            graph.NodeCPUInput.pRecords = &launchGroups;
            graph.NodeCPUInput.RecordStrideInBytes = sizeof(launchGroups);
            cmdList10->DispatchGraph(&graph);
        } else {
            cmdList->Dispatch(groupsX, (itemCount + groupsX - 1u) / groupsX, 1);
        }

        Transition(cmdList, slot.gpuList, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        Transition(cmdList, slot.args, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
        m_current = &slot;
        if (m_loggedMode != mode) {
            // The visible counts are written on the GPU; only the inputs of the dispatch are known here.
            m_loggedMode = mode;
            const std::string groups = useWorkGraph ? " launchGroups=" + std::to_string(launchGroups)
                                     : " groups=" + std::to_string(groupsX) + "x" + std::to_string((itemCount + groupsX - 1u) / groupsX);
            DebugLog(("ClusterVertexRaster: first " + std::string(mode == ClusterRasterMode::WorkGraph ? "workgraph" : "compute") +
                      " select frameIndex=" + std::to_string(frameIndex) +
                      " items=" + std::to_string(itemCount) + " listEntries=" + std::to_string(total) + groups +
                      (mode == ClusterRasterMode::WorkGraph ? std::string(" workGraph=") + (useWorkGraph ? "1" : "0") : std::string()) +
                      " listOffset=" + std::to_string(listOffset) + " argsOffset=" + std::to_string(argsOffset) + "\n").c_str());
        }
        return true;
    }

    bool ClusterVertexRaster::BindGraphics(CommandList& cmdList, uint32_t cullVariant)
    {
        if (!m_current || cullVariant >= 3u) {
            return false;
        }
        cmdList->SetGraphicsRootSignature(m_graphicsRootSignature);
        cmdList->SetPipelineState(m_gbufferPso[cullVariant]);
        cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        cmdList->SetGraphicsRootShaderResourceView(13, m_listVA);
        return true;
    }

    void ClusterVertexRaster::DrawItem(CommandList& cmdList, uint32_t itemIndex, const Selection& selection)
    {
        if (!m_current) {
            return;
        }
        if (m_mode == ClusterRasterMode::Cpu) {
            if (selection.visibleCount != 0u) {
                cmdList->DrawInstanced(kClusterMaxTriangles * 3u, selection.visibleCount, 0, 0);
            }
            return;
        }
        cmdList->ExecuteIndirect(m_drawSignature.Get(), 1, m_current->args.resource->Get(),
                                 m_argsOffset + static_cast<uint64_t>(itemIndex) * sizeof(D3D12_DRAW_ARGUMENTS), nullptr, 0);
    }
}
