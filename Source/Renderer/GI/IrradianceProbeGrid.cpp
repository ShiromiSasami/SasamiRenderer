#define NOMINMAX
#include "Renderer/GI/IrradianceProbeGrid.h"

import Sasami.Common;
#include "Renderer/Utilities/ResourceUploadUtility.h"
#include "Renderer/Resources/ShaderCompilationService.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>
#include <windows.h>

#include "d3dx12.h"

namespace SasamiEngine::inline Renderer
{
    namespace
    {
        bool CompileCS(ID3D12Device* dev, const wchar_t* relPath, const char* entry, std::vector<uint8_t>& outBytecode)
        {
            const std::string profileNarrow =
                "cs_" + ShaderCompilationService::ResolveEffectiveShaderModel(dev, "6_6");
            return ShaderCompilationService::GetOrCompileShaderBytecodeDxc(
                "GI", relPath, entry, profileNarrow.c_str(), outBytecode);
        }

        // GPU mirror of GpuPointLightRT / GpuSpotLightRT (RayTracing/SWRT/SWRT_LightTypes.hlsli).
        // Redeclared here rather than reusing GpuSoftwareRayTracer's private nested types so
        // this GI-only compute pass carries no dependency on unrelated SWRT reflection/ReSTIR code.
        struct GIPointLightGpu
        {
            float pos[3];
            float range;
            float colorIntensity[3];
            float pad;
        };
        static_assert(sizeof(GIPointLightGpu) == 32u);

        struct GISpotLightGpu
        {
            float pos[3];
            float range;
            float dir[3];
            float cosInner;
            float colorIntensity[3];
            float cosOuter;
        };
        static_assert(sizeof(GISpotLightGpu) == 48u);

    } // anonymous namespace

    // =========================================================================
    // Constructor / Destructor
    // =========================================================================

    IrradianceProbeGrid::IrradianceProbeGrid()
    {
        RebuildProbeIndex();
    }

    IrradianceProbeGrid::~IrradianceProbeGrid()
    {
        if (m_cbMapped) {
            if (Resource* cb = GetConstantBufferResource()) {
                cb->Unmap(0, nullptr);
            }
        }
        m_cbMapped = nullptr;
        if (m_lightDataMapped) {
            m_lightDataBuffer.Unmap(0, nullptr);
        }
        m_lightDataMapped = nullptr;
        if (m_device && m_cbBufferHandle.IsValid()) {
            m_device->DestroyRhiResource(m_cbBufferHandle);
        }
        if (m_device && m_probeBufferHandle.IsValid()) {
            m_device->DestroyRhiResource(m_probeBufferHandle);
        }
        m_cbBufferHandle = {};
        m_probeBufferHandle = {};
        m_cbBufferCompat = nullptr;
        m_probeBufferCompat = nullptr;
    }

    // =========================================================================
    // SetGridCount
    // =========================================================================

    void IrradianceProbeGrid::SetGridCount(uint32_t cx, uint32_t cy, uint32_t cz)
    {
        m_countX = std::max(1u, cx);
        m_countY = std::max(1u, cy);
        m_countZ = std::max(1u, cz);
        m_probeMask.clear();
        RebuildProbeIndex();
    }

    // =========================================================================
    // Sparse probe layout
    // =========================================================================

    void IrradianceProbeGrid::SetProbeMask(std::vector<uint8_t> mask)
    {
        m_probeMask = std::move(mask);
        RebuildProbeIndex();
    }

    void IrradianceProbeGrid::RebuildProbeIndex()
    {
        m_probeGridIndex.clear();
        if (!IsGridAddressable()) {
            // AllocateProbeBuffer rejects this grid; no per-point arrays for it.
            m_probeMask.clear();
            return;
        }
        const uint32_t gridCount = GetGridProbeCount();
        if (m_probeMask.size() == gridCount) {
            for (uint32_t i = 0u; i < gridCount; ++i) {
                if (m_probeMask[i] != 0u) {
                    m_probeGridIndex.push_back(i);
                }
            }
        }
        // No mask, or a mask that keeps nothing: every grid point (the dense grid).
        if (m_probeGridIndex.empty()) {
            m_probeMask.clear();
            m_probeGridIndex.resize(gridCount);
            for (uint32_t i = 0u; i < gridCount; ++i) {
                m_probeGridIndex[i] = i;
            }
        }
    }

    std::vector<float> IrradianceProbeGrid::BuildProbeMapData() const
    {
        const uint32_t gridCount = GetGridProbeCount();
        const uint32_t probeCount = GetTotalProbeCount();
        const size_t gridElements = (static_cast<size_t>(gridCount) + 3u) / 4u;
        const size_t probeElements = (static_cast<size_t>(probeCount) + 3u) / 4u;
        std::vector<float> data((gridElements + probeElements) * 4u, -1.0f);
        float* gridToProbe = data.data();
        float* probeToGrid = data.data() + gridElements * 4u;
        for (uint32_t p = 0u; p < probeCount; ++p) {
            gridToProbe[m_probeGridIndex[p]] = static_cast<float>(p);
            probeToGrid[p] = static_cast<float>(m_probeGridIndex[p]);
        }
        return data;
    }

    uint64_t IrradianceProbeGrid::GetProbeBufferElementCount() const
    {
        const uint64_t probeCount = GetTotalProbeCount();
        return probeCount * kElementsPerProbe +
               (static_cast<uint64_t>(GetGridProbeCount()) + 3u) / 4u +
               (probeCount + 3u) / 4u;
    }

    bool IrradianceProbeGrid::UploadProbeMaps(IRHIDevice& device)
    {
        Resource* probeBuffer = GetProbeBufferResource();
        if (!probeBuffer || !probeBuffer->IsValid()) {
            return false;
        }

        const std::vector<float> maps = BuildProbeMapData();
        const uint64_t byteSize = maps.size() * sizeof(float);
        const uint64_t byteOffset = static_cast<uint64_t>(GetTotalProbeCount()) * kElementsPerProbe * sizeof(float) * 4u;

        Resource upload;
        void* mapped = nullptr;
        if (!ResourceUploadUtility::CreateUploadBuffer(device, byteSize, upload, &mapped) || !mapped) {
            return false;
        }
        memcpy(mapped, maps.data(), static_cast<size_t>(byteSize));
        upload.Unmap(0, nullptr);

        CommandAllocator allocator;
        CommandList commandList;
        if (FAILED(device.CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, allocator)) ||
            FAILED(device.CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator, nullptr, commandList))) {
            return false;
        }
        auto toCopy = CD3DX12_RESOURCE_BARRIER::Transition(
            probeBuffer->Get(),
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_COPY_DEST);
        commandList.ResourceBarrier(1, &toCopy);
        commandList.CopyBufferRegion(*probeBuffer, byteOffset, upload, 0u, byteSize);
        auto toSrv = CD3DX12_RESOURCE_BARRIER::Transition(
            probeBuffer->Get(),
            D3D12_RESOURCE_STATE_COPY_DEST,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        commandList.ResourceBarrier(1, &toSrv);
        if (FAILED(commandList.Close())) {
            return false;
        }

        ID3D12CommandList* lists[] = { commandList.Get() };
        device.GetCommandQueue().ExecuteCommandLists(1u, lists);
        device.WaitForGPU();
        return true;
    }

    // =========================================================================
    // FitToSceneBounds
    // Auto-sizes the grid to cover the given world AABB with a margin.
    // =========================================================================

    void IrradianceProbeGrid::FitToSceneBounds(float bMinX, float bMinY, float bMinZ,
                                                float bMaxX, float bMaxY, float bMaxZ,
                                                float margin)
    {
        const float extX = (bMaxX - bMinX) + margin * 2.0f;
        const float extY = (bMaxY - bMinY) + margin * 2.0f;
        const float extZ = (bMaxZ - bMinZ) + margin * 2.0f;

        m_originX = bMinX - margin;
        m_originY = bMinY - margin;
        m_originZ = bMinZ - margin;

        // Compute probe counts to cover the extent with current spacing
        const float sx = std::max(m_spacingX, 0.1f);
        const float sy = std::max(m_spacingY, 0.1f);
        const float sz = std::max(m_spacingZ, 0.1f);
        m_countX = std::max(2u, static_cast<uint32_t>(std::ceil(extX / sx)) + 1u);
        m_countY = std::max(2u, static_cast<uint32_t>(std::ceil(extY / sy)) + 1u);
        m_countZ = std::max(2u, static_cast<uint32_t>(std::ceil(extZ / sz)) + 1u);
        m_probeMask.clear();
        RebuildProbeIndex();
    }

    // =========================================================================
    // FitToSceneBoundsWithBudget
    // Auto-sizes the grid to cover the given world AABB while keeping the total
    // probe count within probeBudget, by coarsening the spacing beforehand.
    // =========================================================================

    void IrradianceProbeGrid::FitToSceneBoundsWithBudget(float bMinX, float bMinY, float bMinZ,
                                                          float bMaxX, float bMaxY, float bMaxZ,
                                                          float margin,
                                                          std::uint32_t probeBudget)
    {
        if (probeBudget == 0u) {
            FitToSceneBounds(bMinX, bMinY, bMinZ, bMaxX, bMaxY, bMaxZ, margin);
            return;
        }

        const float extX = std::max(0.0f, (bMaxX - bMinX) + margin * 2.0f);
        const float extY = std::max(0.0f, (bMaxY - bMinY) + margin * 2.0f);
        const float extZ = std::max(0.0f, (bMaxZ - bMinZ) + margin * 2.0f);
        const double volume = static_cast<double>(extX) * static_cast<double>(extY) * static_cast<double>(extZ);

        if (volume <= 0.0 || extX == 0.0f || extY == 0.0f || extZ == 0.0f) {
            FitToSceneBounds(bMinX, bMinY, bMinZ, bMaxX, bMaxY, bMaxZ, margin);
            return;
        }

        // Target spacing that would yield ~probeBudget probes over this volume.
        // Never go finer than the current spacing -- this function only coarsens.
        const double target = std::cbrt(volume / static_cast<double>(probeBudget));
        const float currentSpacing = std::max(m_spacingX, std::max(m_spacingY, m_spacingZ));
        float spacing = std::max(currentSpacing, static_cast<float>(target));
        m_spacingX = m_spacingY = m_spacingZ = spacing;

        FitToSceneBounds(bMinX, bMinY, bMinZ, bMaxX, bMaxY, bMaxZ, margin);

        // Rounding (ceil + 1 per axis) can still push the count past the budget;
        // coarsen the spacing further and retry until it fits (or we give up).
        constexpr int kMaxIterations = 16;
        for (int iter = 0; iter < kMaxIterations; ++iter) {
            const std::uint64_t totalProbes = static_cast<std::uint64_t>(m_countX) *
                                              static_cast<std::uint64_t>(m_countY) *
                                              static_cast<std::uint64_t>(m_countZ);
            if (totalProbes <= static_cast<std::uint64_t>(probeBudget)) {
                break;
            }
            spacing *= 1.15f;
            m_spacingX = m_spacingY = m_spacingZ = spacing;
            FitToSceneBounds(bMinX, bMinY, bMinZ, bMaxX, bMaxY, bMaxZ, margin);
        }
    }

    // =========================================================================
    // Initialize
    // =========================================================================

    bool IrradianceProbeGrid::Initialize(IRHIDevice& device)
    {
        if (m_initialized) return true;
        m_device = &device;

        ID3D12Device* dev = device.GetDevice();
        if (!dev) return false;

        // ---- Persistently-mapped upload CB ----
        // Slot 0 (256 bytes): GIProbeGridCBData   → bound to b2 in PBR_PS
        // Slots 1..kUpdateCbRing (256 bytes each): GIUpdateCBData → bound to b0 in GI_ProbeUpdate_CS.
        // A ring, not one slot: each dispatch carries its own baseProbeIndex, and with frames in
        // flight a single slot was overwritten by the next frame before the GPU ran this one, so
        // every other 512-probe batch was never baked (4608 of 8932 probes all zero, 2026-11-02).
        constexpr UINT64 kCbSlotSize = 256u;
        constexpr UINT64 kCbTotalSize = kCbSlotSize * (1u + kUpdateCbRing);
        if (device.GetCapabilities().supportsRhiResourceCreation) {
            RhiBufferDesc cbDesc{};
            cbDesc.sizeInBytes = kCbTotalSize;
            cbDesc.strideInBytes = 0u;
            cbDesc.usage = RhiBufferUsageFlags::Constant;
            cbDesc.memoryUsage = RhiMemoryUsage::CpuToGpu;
            cbDesc.initialState = RhiResourceState::Common;
            m_cbBufferHandle = device.CreateRhiBuffer(cbDesc);
            m_cbBufferCompat = device.GetD3D12CompatibilityResource(m_cbBufferHandle);
            if (m_cbBufferCompat) {
                const D3D12_RANGE emptyRange{ 0, 0 };
                if (FAILED(m_cbBufferCompat->Map(0, &emptyRange, reinterpret_cast<void**>(&m_cbMapped)))) {
                    m_cbMapped = nullptr;
                    device.DestroyRhiResource(m_cbBufferHandle);
                    m_cbBufferHandle = {};
                    m_cbBufferCompat = nullptr;
                    return false;
                }
            }
        }
        if (!m_cbMapped) {
            if (!ResourceUploadUtility::CreateUploadBuffer(device, kCbTotalSize,
                                                           m_cbBuffer,
                                                           reinterpret_cast<void**>(&m_cbMapped))) {
                return false;
            }
            m_cbBufferHandle = {};
            m_cbBufferCompat = nullptr;
        }
        // Zero-initialise (giEnabled = 0.0f → GI disabled until first update writes it)
        memset(m_cbMapped, 0, kCbTotalSize);

        // ---- Punctual light data (persistently-mapped upload buffer, root SRVs t6/t7) ----
        // Bound directly by GPU VA (no descriptor view), same style as the BVH buffers.
        {
            const UINT64 lightBufSize =
                static_cast<UINT64>(kMaxPointLights) * sizeof(GIPointLightGpu) +
                static_cast<UINT64>(kMaxSpotLights)  * sizeof(GISpotLightGpu);
            if (!ResourceUploadUtility::CreateUploadBuffer(device, lightBufSize,
                                                           m_lightDataBuffer,
                                                           reinterpret_cast<void**>(&m_lightDataMapped))) {
                return false;
            }
            memset(m_lightDataMapped, 0, lightBufSize);
        }

        // ---- Descriptor heap: [0]=probe SRV (t10), [1]=probe UAV (u0) ----
        D3D12_DESCRIPTOR_HEAP_DESC hd{};
        hd.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        hd.NumDescriptors = 2u;
        hd.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;  // CPU-only for copying
        if (FAILED(device.CreateDescriptorHeap(hd, m_descHeap))) return false;
        m_descStride = device.GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

        // ---- Allocate probe buffer (and create null SRV/UAV for now) ----
        if (!AllocateProbeBuffer(device)) return false;

        // ---- Compile shader + create pipeline ----
        if (!CreatePipeline(device)) {
            Common::Logging::DebugLog(("IrradianceProbeGrid: CreatePipeline failed (" + m_lastPipelineError +
                                       ") - GI will be disabled.\n").c_str());
            // Non-fatal: GI disabled but bindings are still valid
        }

        // Write initial grid parameters to the GPU CB so that debug visualization
        // works even before UpdateProbes() is ever called (e.g. in Raster mode).
        FlushGridCB();

        m_initialized = true;
        return true;
    }

    // =========================================================================
    // AllocateProbeBuffer
    // Allocates (or reallocates) the probe StructuredBuffer and creates SRV/UAV.
    // =========================================================================

    bool IrradianceProbeGrid::AllocateProbeBuffer(IRHIDevice& device, const void* initialData)
    {
        // Same element count = same grid and probe count; the fit functions realloc after a mask change.
        if (!initialData && GetProbeBufferElementCount() == m_probeBufferCapacity) {
            Resource* currentProbeBuffer = GetProbeBufferResource();
            if (currentProbeBuffer && currentProbeBuffer->IsValid()) {
                return true;
            }
        }

        // A buffer created without initial data starts zeroed, so whatever bake progress
        // was recorded for the previous allocation no longer describes its contents.
        // Clearing the progress here keeps IsBaked() honest and makes the next pass write
        // at full weight instead of blending fresh radiance into zeros.
        if (!initialData) {
            ResetBakeState();
            m_everBaked = false;
        }

        ID3D12Device* dev = device.GetDevice();
        if (!dev) return false;
        // The index maps store grid indices as floats.
        if (!IsGridAddressable()) {
            DebugLog("IrradianceProbeGrid: grid has more points than the probe index maps can address.\n");
            return false;
        }

        // float4[kElementsPerProbe] per probe: SH block, then the visibility block, then the index maps
        const UINT64 elementCount = GetProbeBufferElementCount();
        const UINT64 bufSize = elementCount * sizeof(float) * 4u;

        // Frames in flight may still read (lighting) or write (bake) the old buffer; destroying it
        // under them hung the device on a render.giprobes resize (DEVICE_HUNG, 2026-11-07).
        if (m_probeBuffer.IsValid() || m_probeBufferHandle.IsValid()) {
            device.WaitForGPU();
        }
        m_probeBuffer.Reset();
        if (m_probeBufferHandle.IsValid()) {
            device.DestroyRhiResource(m_probeBufferHandle);
        }
        m_probeBufferCompat = nullptr;
        m_probeBufferHandle = {};
        if (device.GetCapabilities().supportsRhiResourceCreation) {
            RhiBufferDesc rhiDesc{};
            rhiDesc.sizeInBytes = bufSize;
            rhiDesc.strideInBytes = sizeof(float) * 4u;
            rhiDesc.usage = RhiBufferUsageFlags::Structured |
                            RhiBufferUsageFlags::ShaderResource |
                            RhiBufferUsageFlags::UnorderedAccess |
                            RhiBufferUsageFlags::CopySource |
                            RhiBufferUsageFlags::CopyDest;
            rhiDesc.memoryUsage = RhiMemoryUsage::GpuOnly;
            rhiDesc.initialState = initialData ? RhiResourceState::CopyDest : RhiResourceState::ShaderResource;
            m_probeBufferHandle = device.CreateRhiBuffer(rhiDesc, initialData);
            m_probeBufferCompat = device.GetD3D12CompatibilityResource(m_probeBufferHandle);
        }

        if (initialData && !m_probeBufferCompat) {
            if (m_probeBufferHandle.IsValid()) {
                device.DestroyRhiResource(m_probeBufferHandle);
                m_probeBufferHandle = {};
            }
            return false;
        }

        if (!m_probeBufferCompat) {
            if (m_probeBufferHandle.IsValid()) {
                device.DestroyRhiResource(m_probeBufferHandle);
                m_probeBufferHandle = {};
            }
            // Allocate default-heap buffer with UAV flag; initial state = PIXEL_SHADER_RESOURCE
            D3D12_HEAP_PROPERTIES heap{}; heap.Type = D3D12_HEAP_TYPE_DEFAULT;
            D3D12_RESOURCE_DESC desc{};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width     = bufSize;
            desc.Height    = desc.DepthOrArraySize = desc.MipLevels = 1;
            desc.SampleDesc.Count = 1;
            desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            desc.Flags  = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            if (FAILED(device.CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                       D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                       nullptr, m_probeBuffer))) {
                return false;
            }
        }

        m_probeBufferCapacity = elementCount;
        Resource* probeBuffer = GetProbeBufferResource();
        if (!probeBuffer || !probeBuffer->IsValid()) {
            return false;
        }

        // ---- SRV (slot 0) ----
        D3D12_CPU_DESCRIPTOR_HANDLE srvCpu = m_descHeap.GetCPUDescriptorHandleForHeapStart();
        if (m_probeBufferHandle.IsValid()) {
            RhiBufferViewDesc viewDesc{};
            viewDesc.type = RhiBufferViewType::Structured;
            viewDesc.sizeInBytes = bufSize;
            viewDesc.strideInBytes = sizeof(float) * 4u;
            if (!device.CreateRhiBufferShaderResourceView(
                    m_probeBufferHandle,
                    viewDesc,
                    RhiCpuDescriptorHandle{ srvCpu.ptr })) {
                device.DestroyRhiResource(m_probeBufferHandle);
                m_probeBufferHandle = {};
                m_probeBufferCompat = nullptr;
                return false;
            }
        } else {
            D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
            srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srvDesc.Format                  = DXGI_FORMAT_UNKNOWN;
            srvDesc.ViewDimension           = D3D12_SRV_DIMENSION_BUFFER;
            srvDesc.Buffer.FirstElement     = 0;
            srvDesc.Buffer.NumElements      = static_cast<UINT>(elementCount);
            srvDesc.Buffer.StructureByteStride = sizeof(float) * 4u;
            dev->CreateShaderResourceView(probeBuffer->Get(), &srvDesc, srvCpu);
        }

        // ---- UAV (slot 1) ----
        D3D12_CPU_DESCRIPTOR_HANDLE uavCpu = m_descHeap.GetCPUDescriptorHandleForHeapStart();
        uavCpu.ptr += m_descStride;
        D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc{};
        uavDesc.Format              = DXGI_FORMAT_UNKNOWN;
        uavDesc.ViewDimension       = D3D12_UAV_DIMENSION_BUFFER;
        uavDesc.Buffer.FirstElement = 0;
        uavDesc.Buffer.NumElements  = static_cast<UINT>(elementCount);
        uavDesc.Buffer.StructureByteStride = sizeof(float) * 4u;
        dev->CreateUnorderedAccessView(probeBuffer->Get(), nullptr, &uavDesc, uavCpu);

        // ---- GPU-visible SRV/UAV handles for root descriptors ----
        // Note: we use root SRV/UAV (inline) so no GPU-visible descriptor heap needed.
        // m_probeSrv and m_probeUav are not used as descriptor table handles;
        // instead callers use GetProbeDataGpuVA() directly.
        m_probeSrv = {};  // not used for root SRV
        m_probeUav = {};  // not used for root UAV

        // Imported data carries its own maps (ImportProbeData checks them); a zeroed buffer needs them.
        if (!initialData && !UploadProbeMaps(device)) {
            DebugLog("IrradianceProbeGrid: uploading the probe index maps failed.\n");
            // The buffer has no maps: make the next UpdateProbes reallocate instead of baking through them.
            m_probeBufferCapacity = 0u;
            return false;
        }

        // Refresh the GPU CB so any caller of ReallocAndClearProbeBuffer() (e.g. FitProbeGridToScene)
        // immediately sees the updated counts/origin in the debug visualization.
        FlushGridCB();

        return true;
    }

    // =========================================================================
    // GetProbeGridCbGpuAddress
    // Returns GPU VA for GIProbeGridCB (slot 0 of m_cbBuffer, 256-byte aligned).
    // =========================================================================

    D3D12_GPU_VIRTUAL_ADDRESS IrradianceProbeGrid::GetProbeGridCbGpuAddress() const
    {
        Resource* cb = GetConstantBufferResource();
        return (cb && cb->IsValid()) ? cb->GetGPUVirtualAddress() : 0u;
    }

    // =========================================================================
    // GetProbeDataGpuVA
    // =========================================================================

    D3D12_GPU_VIRTUAL_ADDRESS IrradianceProbeGrid::GetProbeDataGpuVA() const
    {
        Resource* probeBuffer = GetProbeBufferResource();
        return (probeBuffer && probeBuffer->IsValid()) ? probeBuffer->GetGPUVirtualAddress() : 0u;
    }

    Resource* IrradianceProbeGrid::GetProbeBufferResource() const
    {
        return m_probeBufferCompat ? m_probeBufferCompat : const_cast<Resource*>(&m_probeBuffer);
    }

    Resource* IrradianceProbeGrid::GetConstantBufferResource() const
    {
        return m_cbBufferCompat ? m_cbBufferCompat : const_cast<Resource*>(&m_cbBuffer);
    }

    // =========================================================================
    // CreatePipeline
    // =========================================================================

    bool IrradianceProbeGrid::CreatePipeline(IRHIDevice& device)
    {
        ID3D12Device* dev = device.GetDevice();
        if (!dev) return false;

        // Root signature:
        //  [0] Root CBV  (b0): GIUpdateCB
        //  [1] Root SRV  (t0): g_bvhNodes
        //  [2] Root SRV  (t1): g_triangles
        //  [3] Root SRV  (t2): g_meshInfos
        //  [4] Root SRV  (t3): g_instances
        //  [5] Root SRV  (t4): g_tlasNodes
        //  [6] Root SRV  (t5): g_materials
        //  [7] Root SRV  (t6): g_pointLights
        //  [8] Root SRV  (t7): g_spotLights
        //  [9] Root UAV  (u0): g_probeSHOutput
        // Built through IRhiDevice; the device owns the root signature and PSO, this class borrows them.
        // CreateRhiPipelineLayout makes one root parameter per binding, in this order.
        auto rootDescriptor = [](RhiBindingType type, uint32_t reg) {
            RhiBindingRangeDesc b{};
            b.type = type;
            b.baseRegister = reg;
            b.inlineRootDescriptor = true;
            b.bufferResource = true;
            return b;
        };
        RhiBindingRangeDesc bindings[10]{};
        bindings[0] = rootDescriptor(RhiBindingType::ConstantBuffer, 0);
        for (uint32_t i = 0; i < 8u; ++i) {
            bindings[1 + i] = rootDescriptor(RhiBindingType::ShaderResource, i);
        }
        bindings[9] = rootDescriptor(RhiBindingType::UnorderedAccess, 0);
        RhiPipelineLayoutDesc layoutDesc{};
        layoutDesc.bindings = bindings;
        layoutDesc.bindingCount = 10;
        layoutDesc.allowInputAssembler = false;
        const RhiPipelineLayoutHandle layout = device.CreateRhiPipelineLayout(layoutDesc);
        const RhiPipelineLayoutHandle bindableLayout =
            layout.IsValid() ? device.GetBindablePipelineLayoutHandle(layout) : RhiPipelineLayoutHandle{};
        if (!bindableLayout.IsValid()) {
            m_lastPipelineError = "RootSignature: CreateRhiPipelineLayout failed";
            return false;
        }
        m_rootSig = reinterpret_cast<ID3D12RootSignature*>(static_cast<uintptr_t>(bindableLayout.id));

        std::vector<uint8_t> cs;
        if (!CompileCS(dev, L"RayTracing/GI/GI_ProbeUpdate_CS.hlsl", "CS_ProbeUpdate", cs)) {
            m_lastPipelineError = "ShaderCompile: ShaderCompilationService: failed to compile shader";
            return false;
        }
        RhiComputePipelineDesc desc{};
        desc.layout = layout;
        desc.shader.bytecode = cs.data();
        desc.shader.bytecodeSize = cs.size();
        desc.shader.entryPoint = "CS_ProbeUpdate";
        desc.shader.stage = RhiShaderStageFlags::Compute;
        const RhiPipelineHandle pipeline = device.CreateRhiComputePipeline(desc);
        const RhiPipelineHandle bindable =
            pipeline.IsValid() ? device.GetBindablePipelineHandle(pipeline) : RhiPipelineHandle{};
        if (!bindable.IsValid()) {
            m_lastPipelineError = "PSO: CreateRhiComputePipeline failed";
            return false;
        }
        m_pso = reinterpret_cast<ID3D12PipelineState*>(static_cast<uintptr_t>(bindable.id));
        return true;
    }

    // =========================================================================
    // FlushGridCB
    // Writes current grid parameters into the persistently-mapped GPU CB slot 0.
    // Called from Initialize() and AllocateProbeBuffer() so the debug visualization
    // always has up-to-date values even when UpdateProbes() is never called (Raster mode).
    // =========================================================================

    void IrradianceProbeGrid::FlushGridCB() const
    {
        if (!m_cbMapped) return;
        GIProbeGridCBData gridCB{};
        FillProbeGridCB(gridCB);
        memcpy(m_cbMapped, &gridCB, sizeof(gridCB));
    }

    // =========================================================================
    // FillProbeGridCB
    // =========================================================================

    void IrradianceProbeGrid::FillProbeGridCB(GIProbeGridCBData& out) const
    {
        out.probeOrigin[0] = m_originX;
        out.probeOrigin[1] = m_originY;
        out.probeOrigin[2] = m_originZ;
        out.giIntensity    = m_giIntensity;
        out.probeSpacing[0] = m_spacingX;
        out.probeSpacing[1] = m_spacingY;
        out.probeSpacing[2] = m_spacingZ;
        out.giEnabled      = (m_enabled && m_pso && m_everBaked) ? 1.0f : 0.0f;
        out.probeCountX    = m_countX;
        out.probeCountY    = m_countY;
        out.probeCountZ    = m_countZ;
        out.probeTotalCount = GetTotalProbeCount();
        out.probeBackfaceThreshold = m_backfaceThreshold;
        out.probeNormalBias = m_normalBias;
        out.probeDataValid = (m_pso && m_everBaked) ? 1.0f : 0.0f;
    }

    // =========================================================================
    // FillUpdateCB
    // =========================================================================

    void IrradianceProbeGrid::FillUpdateCB(const UpdateDesc& desc,
                                            uint32_t baseIdx, uint32_t count,
                                            GIUpdateCBData& out) const
    {
        out.probeOrigin[0]  = m_originX;
        out.probeOrigin[1]  = m_originY;
        out.probeOrigin[2]  = m_originZ;
        out.probeTotalCount = GetTotalProbeCount();
        out.probeSpacing[0] = m_spacingX;
        out.probeSpacing[1] = m_spacingY;
        out.probeSpacing[2] = m_spacingZ;
        out.twoSidedHits    = desc.backfaceMode;
        out.probeCountX     = m_countX;
        out.probeCountY     = m_countY;
        out.probeCountZ     = m_countZ;
        out.baseProbeIndex  = baseIdx;
        // First pass after a reset writes the traced irradiance at full weight.
        // The probe buffer is zero-initialised (AllocateProbeBuffer) and every probe is
        // dispatched exactly once per pass, so blending with m_emaAlpha here would leave
        // the baked field at alpha * radiance -- e.g. 1% of the correct value at
        // ema_alpha = 0.01, which reads as "GI does nothing". EMA is meaningful only
        // once a full pass has produced valid data (continuous-mode refresh passes).
        // Continuous mode calls ResetBakeState after every pass, so IsBaked() alone is
        // never true there; blendWithHistory carries "the buffer holds a finished pass".
        out.emaAlpha        = (IsBaked() || desc.blendWithHistory) ? m_emaAlpha : 1.0f;
        out.maxTraceDistance = m_maxTraceDistance;
        out.shadowBias      = desc.shadowBias;
        out.frameIndex      = desc.frameIndex;
        out.dirLightDir[0]  = desc.dirLightDir[0];
        out.dirLightDir[1]  = desc.dirLightDir[1];
        out.dirLightDir[2]  = desc.dirLightDir[2];
        out.dirLightIntensity = desc.dirLightIntensity;
        out.dirLightColor[0] = desc.dirLightColor[0];
        out.dirLightColor[1] = desc.dirLightColor[1];
        out.dirLightColor[2] = desc.dirLightColor[2];
        out.ambientIntensity = desc.ambientIntensity;
        out.ambientColor[0]  = desc.ambientColor[0];
        out.ambientColor[1]  = desc.ambientColor[1];
        out.ambientColor[2]  = desc.ambientColor[2];
        out.probesThisDispatch = count;

        out.pointLightCount = desc.pointLights
            ? std::min(static_cast<uint32_t>(desc.pointLights->size()), kMaxPointLights) : 0u;
        out.spotLightCount = desc.spotLights
            ? std::min(static_cast<uint32_t>(desc.spotLights->size()), kMaxSpotLights) : 0u;
        out.punctualLightFalloff = desc.punctualLightFalloff;
        out.bounceGain = desc.bounceGain;
        // A zeroed buffer (fresh allocation) holds no moments either, so it resets too; the
        // shader starts every texel at the clamp distance then.
        out.visibilityReset = (desc.resetVisibility || !m_everBaked) ? 1u : 0u;
        out.visibilityMinAlpha = desc.blendWithHistory ? m_emaAlpha : 0.0f;
        out.probeBackfaceThreshold = m_backfaceThreshold;
        out.skyRadianceScale = desc.skyRadianceScale;
        out.relocatePass = desc.relocatePass ? 1u : 0u;
        out.resetProbeOffset = desc.resetProbeOffset ? 1u : 0u;
    }

    // =========================================================================
    // FillLightDataBuffer
    // Converts desc.pointLights/spotLights into the GPU light layout expected by
    // GI_ProbeUpdate_CS.hlsl and writes them into the persistently-mapped light buffer.
    // Same conversion (yaw/pitch -> direction, color*intensity) as
    // GpuSoftwareRayTracer's SWRT reflection/ReSTIR light upload.
    // =========================================================================

    void IrradianceProbeGrid::FillLightDataBuffer(const UpdateDesc& desc) const
    {
        if (!m_lightDataMapped) return;

        auto* pointDst = reinterpret_cast<GIPointLightGpu*>(m_lightDataMapped);
        if (desc.pointLights) {
            const uint32_t nPt = std::min(static_cast<uint32_t>(desc.pointLights->size()), kMaxPointLights);
            for (uint32_t i = 0; i < nPt; ++i) {
                const RenderPointLight& src = (*desc.pointLights)[i];
                pointDst[i].pos[0] = src.pos[0];
                pointDst[i].pos[1] = src.pos[1];
                pointDst[i].pos[2] = src.pos[2];
                pointDst[i].range  = src.range;
                pointDst[i].colorIntensity[0] = src.color[0] * src.intensity;
                pointDst[i].colorIntensity[1] = src.color[1] * src.intensity;
                pointDst[i].colorIntensity[2] = src.color[2] * src.intensity;
                pointDst[i].pad = 0.0f;
            }
        }

        uint8_t* spotBase = m_lightDataMapped + static_cast<size_t>(kMaxPointLights) * sizeof(GIPointLightGpu);
        auto* spotDst = reinterpret_cast<GISpotLightGpu*>(spotBase);
        if (desc.spotLights) {
            const uint32_t nSp = std::min(static_cast<uint32_t>(desc.spotLights->size()), kMaxSpotLights);
            for (uint32_t i = 0; i < nSp; ++i) {
                const RenderSpotLight& src = (*desc.spotLights)[i];
                spotDst[i].pos[0] = src.pos[0];
                spotDst[i].pos[1] = src.pos[1];
                spotDst[i].pos[2] = src.pos[2];
                spotDst[i].range  = src.range;
                float dir[3]{};
                Math::DirectionFromYawPitch(src.yaw, src.pitch, dir);
                spotDst[i].dir[0] = dir[0];
                spotDst[i].dir[1] = dir[1];
                spotDst[i].dir[2] = dir[2];
                spotDst[i].cosInner = std::cos(src.innerAngle);
                spotDst[i].colorIntensity[0] = src.color[0] * src.intensity;
                spotDst[i].colorIntensity[1] = src.color[1] * src.intensity;
                spotDst[i].colorIntensity[2] = src.color[2] * src.intensity;
                spotDst[i].cosOuter = std::cos(src.outerAngle);
            }
        }
    }

    // =========================================================================
    // UpdateProbes
    // =========================================================================

    bool IrradianceProbeGrid::UpdateProbes(const UpdateDesc& desc,
                                            const GpuSoftwareRayTracer::BvhGpuAddresses& bvhAddrs,
                                            IRHIDevice& device,
                                            CommandList& cmdList)
    {
        // An explicit bake (render.gibake) runs while GI is off too, so the probes are ready when GI
        // is switched on later. giEnabled in the CB still follows m_enabled, so lighting stays off.
        if (!m_initialized || !m_pso || (!m_enabled && !m_explicitBakeActive)) {
            if (m_initialized && !m_pso && !m_psoMissingLogged) {
                m_psoMissingLogged = true;
                OutputDebugStringA("IrradianceProbeGrid::UpdateProbes: PSO is null (GI shader compile failed). GI bake will not proceed.\n");
            }
            // Even when disabled, update the probe grid CB so the shader knows GI is off
            if (m_cbMapped) {
                GIProbeGridCBData gridCB{};
                FillProbeGridCB(gridCB);
                memcpy(m_cbMapped, &gridCB, sizeof(gridCB));
            }
            return true;
        }

        // Ensure probe buffer matches current grid size
        if (GetProbeBufferElementCount() != m_probeBufferCapacity) {
            if (!AllocateProbeBuffer(device)) return false;
        }

        const uint32_t totalProbes = GetTotalProbeCount();
        if (totalProbes == 0) return true;

        // Wrap round-robin index
        if (m_nextProbeIdx >= totalProbes)
            m_nextProbeIdx = 0u;

        const uint32_t probesThisFrame = std::min(kProbesPerFrame, totalProbes - m_nextProbeIdx);

        // ---- Write constants ----
        if (m_cbMapped) {
            // Slot 0: GIProbeGridCBData (for PBR_PS binding)
            GIProbeGridCBData gridCB{};
            FillProbeGridCB(gridCB);
            memcpy(m_cbMapped, &gridCB, sizeof(gridCB));

            // Slot 1: GIUpdateCBData (for probe update CS)
            GIUpdateCBData updateCB{};
            FillUpdateCB(desc, m_nextProbeIdx, probesThisFrame, updateCB);
            m_updateCbSlot = (m_updateCbSlot + 1u) % kUpdateCbRing;
            memcpy(m_cbMapped + 256u * (1u + m_updateCbSlot), &updateCB, sizeof(updateCB));
        }

        // ---- Write punctual light data (t6/t7) ----
        FillLightDataBuffer(desc);

        ID3D12GraphicsCommandList* cl = cmdList.Get();
        if (!cl) return false;

        // ---- Transition probe buffer: PIXEL_SHADER_RESOURCE → UNORDERED_ACCESS ----
        Resource* probeBuffer = GetProbeBufferResource();
        Resource* cbBuffer = GetConstantBufferResource();
        if (!probeBuffer || !probeBuffer->IsValid() || !cbBuffer || !cbBuffer->IsValid()) {
            return false;
        }

        auto barToUAV = CD3DX12_RESOURCE_BARRIER::Transition(
            probeBuffer->Get(),
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        cl->ResourceBarrier(1, &barToUAV);

        // ---- Dispatch ----
        cl->SetPipelineState(m_pso);
        cl->SetComputeRootSignature(m_rootSig);

        const D3D12_GPU_VIRTUAL_ADDRESS updateCbGpu =
            cbBuffer->GetGPUVirtualAddress() + 256u * (1u + m_updateCbSlot);
        cl->SetComputeRootConstantBufferView(0, updateCbGpu);
        cl->SetComputeRootShaderResourceView (1, bvhAddrs.bvhNodes);
        cl->SetComputeRootShaderResourceView (2, bvhAddrs.triangles);
        cl->SetComputeRootShaderResourceView (3, bvhAddrs.meshInfo);
        cl->SetComputeRootShaderResourceView (4, bvhAddrs.instances);
        cl->SetComputeRootShaderResourceView (5, bvhAddrs.tlasNodes);
        cl->SetComputeRootShaderResourceView (6, bvhAddrs.materials);
        const D3D12_GPU_VIRTUAL_ADDRESS pointLightsVA = m_lightDataBuffer.GetGPUVirtualAddress();
        const D3D12_GPU_VIRTUAL_ADDRESS spotLightsVA =
            pointLightsVA + static_cast<UINT64>(kMaxPointLights) * sizeof(GIPointLightGpu);
        cl->SetComputeRootShaderResourceView (7, pointLightsVA);
        cl->SetComputeRootShaderResourceView (8, spotLightsVA);
        cl->SetComputeRootUnorderedAccessView(9, probeBuffer->GetGPUVirtualAddress());

        // One thread group per probe, 64 threads per group
#if defined(_DEBUG)
        DebugIncrementDispatchCount();
        {
            char buf[256];
            snprintf(buf, sizeof(buf),
                "[DispatchDiag] idx=%u pass=IrradianceProbeGrid_UpdateProbes instancesVA=0x%llX gen=%llu instancesHandleId=%llu\n",
                DebugGetDispatchCount(), (unsigned long long)bvhAddrs.instances,
                (unsigned long long)bvhAddrs.generation, (unsigned long long)bvhAddrs.instancesHandleId);
            DebugLog(buf);
        }
#endif
        cl->Dispatch(probesThisFrame, 1, 1);

        // ---- UAV barrier (ensure writes are visible) ----
        auto uavBarrier = CD3DX12_RESOURCE_BARRIER::UAV(probeBuffer->Get());
        cl->ResourceBarrier(1, &uavBarrier);

        // ---- Transition back: UNORDERED_ACCESS → PIXEL_SHADER_RESOURCE ----
        auto barToSRV = CD3DX12_RESOURCE_BARRIER::Transition(
            probeBuffer->Get(),
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        cl->ResourceBarrier(1, &barToSRV);

        // Advance round-robin index
        m_nextProbeIdx           += probesThisFrame;
        m_totalProbesDispatched  += probesThisFrame;
        // A relocation pass writes no irradiance, so it must not switch the lighting on.
        if (IsBaked() && !desc.relocatePass) {
            m_everBaked = true;
            // FillProbeGridCB gates giEnabled on m_everBaked; refresh the CB after
            // the final dispatch so lighting can consume the completed probes.
            FlushGridCB();
        }

        return true;
    }

    uint32_t IrradianceProbeGrid::GetBakedProbeCount() const
    {
        const uint32_t total = GetTotalProbeCount();
        return std::min(m_totalProbesDispatched, total);
    }

    uint64_t IrradianceProbeGrid::GetProbeDataSizeBytes() const
    {
        return GetProbeBufferElementCount() * sizeof(float) * 4u;
    }

    bool IrradianceProbeGrid::ExportProbeData(IRHIDevice& device, std::vector<uint8_t>& outData) const
    {
        outData.clear();
        if (!m_initialized || !m_everBaked || !m_probeBufferHandle.IsValid()) {
            return false;
        }

        const uint64_t byteSize = GetProbeDataSizeBytes();
        if (byteSize == 0u) {
            return false;
        }

        outData.resize(static_cast<size_t>(byteSize));
        if (!ReadProbeBufferBytes(device, 0u, byteSize, outData.data())) {
            outData.clear();
            return false;
        }
        return true;
    }

    int32_t IrradianceProbeGrid::FindStoredProbe(uint32_t gridIndex) const
    {
        const auto it = std::lower_bound(m_probeGridIndex.begin(), m_probeGridIndex.end(), gridIndex);
        if (it == m_probeGridIndex.end() || *it != gridIndex) {
            return -1;
        }
        return static_cast<int32_t>(it - m_probeGridIndex.begin());
    }

    void IrradianceProbeGrid::GetGridPointPosition(uint32_t gridIndex, float outPosition[3]) const
    {
        // Same decode as DebugProbeGrid_VS / GI_ProbeLinearIndex: x fastest.
        const uint32_t x = gridIndex % m_countX;
        const uint32_t y = (gridIndex / m_countX) % m_countY;
        const uint32_t z = gridIndex / (m_countX * m_countY);
        outPosition[0] = m_originX + static_cast<float>(x) * m_spacingX;
        outPosition[1] = m_originY + static_cast<float>(y) * m_spacingY;
        outPosition[2] = m_originZ + static_cast<float>(z) * m_spacingZ;
    }

    bool IrradianceProbeGrid::ReadProbeSh(IRHIDevice& device, uint32_t storedIndex,
                                          float outSh[kShCoefficientCount][4]) const
    {
        // The buffer must already hold the current layout; UpdateProbes reallocates on the same test.
        if (!m_initialized || !m_probeBufferHandle.IsValid() || storedIndex >= GetTotalProbeCount() ||
            GetProbeBufferElementCount() != m_probeBufferCapacity) {
            return false;
        }
        constexpr uint64_t shBytes = kShCoefficientCount * sizeof(float) * 4u;
        return ReadProbeBufferBytes(device, static_cast<uint64_t>(storedIndex) * shBytes, shBytes, outSh);
    }

    void IrradianceProbeGrid::EvaluateIrradianceSh(const float sh[kShCoefficientCount][4], const float n[3],
                                                   float outRgb[3])
    {
        // Constants, window and cosine-lobe factors as GI_EvaluateProbeSH (keep the two in step).
        constexpr float kPi = 3.14159265f;
        constexpr float kWindowL1 = 0.75f;
        constexpr float kWindowL2 = 0.25f;
        const float x = n[0], y = n[1], z = n[2];
        const float basis[kShCoefficientCount] = {
            0.282095f * kPi,
            (0.488603f * y) * 2.09439510f * kWindowL1,
            (0.488603f * z) * 2.09439510f * kWindowL1,
            (0.488603f * x) * 2.09439510f * kWindowL1,
            (1.092548f * x * y) * 0.78539816f * kWindowL2,
            (1.092548f * y * z) * 0.78539816f * kWindowL2,
            (0.315392f * (3.0f * z * z - 1.0f)) * 0.78539816f * kWindowL2,
            (1.092548f * x * z) * 0.78539816f * kWindowL2,
            (0.546274f * (x * x - y * y)) * 0.78539816f * kWindowL2,
        };
        for (int c = 0; c < 3; ++c) {
            float sum = 0.0f;
            for (uint32_t i = 0u; i < kShCoefficientCount; ++i) {
                sum += sh[i][c] * basis[i];
            }
            outRgb[c] = std::max(sum, 0.0f);
        }
    }

    bool IrradianceProbeGrid::ReadProbeBufferBytes(IRHIDevice& device, uint64_t byteOffset, uint64_t byteSize,
                                                   void* out) const
    {
        Resource* probeBuffer = GetProbeBufferResource();
        if (!probeBuffer || !probeBuffer->IsValid() || byteSize == 0u) {
            return false;
        }

        device.WaitForGPU();

        RhiBufferDesc readbackDesc{};
        readbackDesc.sizeInBytes = byteSize;
        readbackDesc.strideInBytes = sizeof(float) * 4u;
        readbackDesc.usage = RhiBufferUsageFlags::CopyDest;
        readbackDesc.memoryUsage = RhiMemoryUsage::GpuToCpu;
        readbackDesc.initialState = RhiResourceState::CopyDest;

        RhiBufferHandle readbackHandle = device.CreateRhiBuffer(readbackDesc);
        if (!readbackHandle.IsValid()) {
            return false;
        }

        bool ok = false;
        Resource* readbackBuffer = device.GetD3D12CompatibilityResource(readbackHandle);
        if (readbackBuffer && readbackBuffer->IsValid()) {
            CommandAllocator allocator;
            CommandList commandList;
            if (SUCCEEDED(device.CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, allocator)) &&
                SUCCEEDED(device.CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator, nullptr, commandList))) {
                auto toCopy = CD3DX12_RESOURCE_BARRIER::Transition(
                    probeBuffer->Get(),
                    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                    D3D12_RESOURCE_STATE_COPY_SOURCE);
                commandList.ResourceBarrier(1, &toCopy);
                commandList.CopyBufferRegion(*readbackBuffer, 0u, *probeBuffer, byteOffset, byteSize);
                auto toSrv = CD3DX12_RESOURCE_BARRIER::Transition(
                    probeBuffer->Get(),
                    D3D12_RESOURCE_STATE_COPY_SOURCE,
                    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                commandList.ResourceBarrier(1, &toSrv);

                if (SUCCEEDED(commandList.Close())) {
                    ID3D12CommandList* lists[] = { commandList.Get() };
                    device.GetCommandQueue().ExecuteCommandLists(1u, lists);
                    device.WaitForGPU();
                    ok = device.ReadRhiBuffer(readbackHandle, 0u, out, byteSize);
                }
            }
        }

        device.DestroyRhiResource(readbackHandle);
        return ok;
    }

    bool IrradianceProbeGrid::ImportProbeData(IRHIDevice& device, const void* data, uint64_t sizeInBytes)
    {
        if (!m_initialized || !data || sizeInBytes == 0u ||
            sizeInBytes != GetProbeDataSizeBytes() ||
            !device.GetCapabilities().supportsRhiResourceCreation) {
            return false;
        }
        // The cache must have been baked with the same probe mask: its index maps sit at the tail.
        const std::vector<float> maps = BuildProbeMapData();
        const uint64_t mapBytes = maps.size() * sizeof(float);
        if (mapBytes > sizeInBytes ||
            std::memcmp(static_cast<const uint8_t*>(data) + (sizeInBytes - mapBytes), maps.data(), mapBytes) != 0) {
            return false;
        }

        device.WaitForGPU();
        if (!AllocateProbeBuffer(device, data)) {
            return false;
        }

        Resource* probeBuffer = GetProbeBufferResource();
        if (!probeBuffer || !probeBuffer->IsValid()) {
            return false;
        }

        CommandAllocator allocator;
        CommandList commandList;
        if (FAILED(device.CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, allocator)) ||
            FAILED(device.CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator, nullptr, commandList))) {
            return false;
        }

        auto toSrv = CD3DX12_RESOURCE_BARRIER::Transition(
            probeBuffer->Get(),
            D3D12_RESOURCE_STATE_COPY_DEST,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        commandList.ResourceBarrier(1, &toSrv);
        if (FAILED(commandList.Close())) {
            return false;
        }

        ID3D12CommandList* lists[] = { commandList.Get() };
        device.GetCommandQueue().ExecuteCommandLists(1u, lists);
        device.WaitForGPU();

        m_nextProbeIdx = GetTotalProbeCount();
        m_totalProbesDispatched = GetTotalProbeCount();
        m_everBaked = true;
        FlushGridCB();
        return true;
    }

    void IrradianceProbeGrid::ResetBakeState()
    {
        m_nextProbeIdx          = 0u;
        m_totalProbesDispatched = 0u;
    }

    bool IrradianceProbeGrid::ReallocAndClearProbeBuffer(IRHIDevice& device)
    {
        // Force a fresh zero-initialized allocation by invalidating the current capacity.
        m_probeBufferCapacity = 0u;
        ResetBakeState();
        m_everBaked = false; // stale SH data was just discarded; lighting must wait for a fresh pass
        return m_initialized ? AllocateProbeBuffer(device) : true;
    }

} // namespace SasamiEngine::Renderer
