#define NOMINMAX
#include "Renderer/VirtualGeometry/ClusterHzb.h"

#include <algorithm>
#include <cstring>
#include <string>

#include "d3dx12.h"
#include "Common/Tools/DebugOutput.h"
#include "Renderer/Culling/GpuHzbBuilder.h"
#include "Renderer/Resources/ShaderCompilationService.h"

namespace
{
    constexpr wchar_t kClusterHzbShaderPath[] = L"Compute/Culling/ClusterHzb_CS.hlsl";
    constexpr uint32_t kThreadGroupSize = 8u;  // [numthreads(8, 8, 1)] in ClusterHzb_CS.hlsl

    // Mirror of HzbLevelConstants (b0 root constants).
    struct HzbLevelConstants
    {
        uint32_t srcOffset = 0;
        uint32_t srcWidth = 0;
        uint32_t srcHeight = 0;
        uint32_t dstOffset = 0;
        uint32_t dstWidth = 0;
        uint32_t dstHeight = 0;
        uint32_t arraySlice = 0;   // CSCopyDepthArray only
        uint32_t reduceShift = 0;  // CSCopyDepthArray only
        uint32_t srcOriginX = 0;   // CSCopyDepthArray only: cascade rect origin in the atlas
        uint32_t srcOriginY = 0;
    };
    constexpr UINT kHzbConstantCount = sizeof(HzbLevelConstants) / sizeof(uint32_t);
    static_assert(sizeof(HzbLevelConstants) == 40, "HzbLevelConstants must match the 10 root constants of ClusterHzb_CS.");

    uint32_t GroupCount(uint32_t texels)
    {
        return (texels + kThreadGroupSize - 1u) / kThreadGroupSize;
    }
}

namespace SasamiEngine::Renderer
{
    ClusterHzb::~ClusterHzb()
    {
        Release();
    }

    bool ClusterHzb::Initialize(GraphicsDevice& device)
    {
        Release();
        m_device = &device;
        if (!CreateRootSignatureAndPsos()) {
            DebugLog("ClusterHzb::Initialize: failed to create the root signature/PSOs.\n");
            Release();
            return false;
        }
        return true;
    }

    void ClusterHzb::Release()
    {
        if (m_device) {
            for (const RetiredPyramid& retired : m_retired) {
                if (retired.handle.IsValid()) {
                    m_device->DestroyRhiResource(retired.handle);
                }
            }
            if (m_pyramidHandle.IsValid()) {
                m_device->DestroyRhiResource(m_pyramidHandle);
            }
        }
        m_retired.clear();
        m_pyramidHandle = {};
        m_pyramidCompat = nullptr;
        m_pyramidState = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        m_copyPso.Reset();
        m_copyArrayPso.Reset();
        m_downsamplePso.Reset();
        m_rootSignature.Reset();
        m_width = 0;
        m_height = 0;
        m_levelCount = 0;
        m_srcWidth = 0;
        m_srcHeight = 0;
        m_recorded = false;
        m_device = nullptr;
    }

    bool ClusterHzb::CreateRootSignatureAndPsos()
    {
        ID3D12Device* dev = m_device ? m_device->GetDevice() : nullptr;
        if (!dev) return false;

        // [0] 10 root constants (b0): HzbLevelConstants
        // [1] descriptor table, SRV t0: scene depth
        // [2] root UAV (u0): pyramid
        // [3] descriptor table, SRV t0 space1: shadow cascade array (CSCopyDepthArray)
        CD3DX12_DESCRIPTOR_RANGE depthRange;
        depthRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0);
        CD3DX12_DESCRIPTOR_RANGE depthArrayRange;
        depthArrayRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 1);
        CD3DX12_ROOT_PARAMETER params[4];
        params[0].InitAsConstants(kHzbConstantCount, 0);
        params[1].InitAsDescriptorTable(1, &depthRange);
        params[2].InitAsUnorderedAccessView(0);
        params[3].InitAsDescriptorTable(1, &depthArrayRange);

        D3D12_ROOT_SIGNATURE_DESC rsDesc{};
        rsDesc.NumParameters = 4;
        rsDesc.pParameters   = params;
        rsDesc.Flags         = D3D12_ROOT_SIGNATURE_FLAG_NONE;

        ComPtr<ID3DBlob> rsBlob, rsError;
        if (FAILED(D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1,
                                               rsBlob.ReleaseAndGetAddressOf(), rsError.ReleaseAndGetAddressOf()))) {
            if (rsError && rsError->GetBufferSize() > 0) {
                DebugLog(static_cast<const char*>(rsError->GetBufferPointer()));
            }
            DebugLog("ClusterHzb: root signature serialize failed.\n");
            return false;
        }
        if (FAILED(dev->CreateRootSignature(0, rsBlob->GetBufferPointer(), rsBlob->GetBufferSize(),
                                            IID_PPV_ARGS(m_rootSignature.ReleaseAndGetAddressOf())))) {
            DebugLog("ClusterHzb: CreateRootSignature failed.\n");
            return false;
        }

        const std::string profile = "cs_" + ShaderCompilationService::ResolveEffectiveShaderModel(dev, "6_6");
        auto createPso = [&](const char* entry, ComPtr<ID3D12PipelineState>& outPso) {
            std::vector<uint8_t> bytecode;
            if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc(
                    "ClusterHzb", kClusterHzbShaderPath, entry, profile.c_str(), bytecode)) {
                DebugLog((std::string("ClusterHzb: failed to compile ") + entry + "\n").c_str());
                return false;
            }
            D3D12_COMPUTE_PIPELINE_STATE_DESC psoDesc{};
            psoDesc.pRootSignature = m_rootSignature.Get();
            psoDesc.CS             = { bytecode.data(), bytecode.size() };
            if (FAILED(dev->CreateComputePipelineState(&psoDesc, IID_PPV_ARGS(outPso.ReleaseAndGetAddressOf())))) {
                DebugLog((std::string("ClusterHzb: CreateComputePipelineState failed for ") + entry + "\n").c_str());
                return false;
            }
            return true;
        };
        return createPso("CSCopyDepth", m_copyPso) && createPso("CSCopyDepthArray", m_copyArrayPso) &&
               createPso("CSDownsample", m_downsamplePso);
    }

    bool ClusterHzb::EnsurePyramid(uint32_t width, uint32_t height)
    {
        if (m_pyramidCompat && m_width == width && m_height == height) {
            return true;
        }

        uint32_t totalFloats = 0;
        const std::vector<Culling::GpuHzbLevel> layout = Culling::GpuHzbBuilder::ComputeLayout(width, height, totalFloats);
        if (layout.empty() || totalFloats == 0) {
            return false;
        }

        RhiBufferDesc desc{};
        desc.sizeInBytes = static_cast<uint64_t>(totalFloats) * sizeof(float);
        desc.strideInBytes = sizeof(float);
        desc.usage = RhiBufferUsageFlags::Structured | RhiBufferUsageFlags::ShaderResource |
                     RhiBufferUsageFlags::UnorderedAccess;
        desc.memoryUsage = RhiMemoryUsage::GpuOnly;
        desc.initialState = RhiResourceState::UnorderedAccess;
        const RhiBufferHandle handle = m_device->CreateRhiBuffer(desc);
        Resource* compat = m_device->GetD3D12CompatibilityResource(handle);
        if (!compat || !compat->IsValid()) {
            if (handle.IsValid()) {
                m_device->DestroyRhiResource(handle);
            }
            DebugLog("ClusterHzb: failed to create the pyramid buffer.\n");
            return false;
        }

        // The old pyramid may still be read by frames in flight.
        if (m_pyramidHandle.IsValid()) {
            m_retired.push_back({ m_pyramidHandle, kRetireRecords });
        }
        m_pyramidHandle = handle;
        m_pyramidCompat = compat;
        m_pyramidState = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        m_width = width;
        m_height = height;
        m_levelCount = static_cast<uint32_t>(layout.size());
        m_recorded = false;
        return true;
    }

    void ClusterHzb::TickRetired()
    {
        for (size_t i = m_retired.size(); i-- > 0;) {
            if (m_retired[i].recordsRemaining > 0) {
                --m_retired[i].recordsRemaining;
            }
            if (m_retired[i].recordsRemaining == 0) {
                if (m_retired[i].handle.IsValid()) {
                    m_device->DestroyRhiResource(m_retired[i].handle);
                }
                m_retired.erase(m_retired.begin() + static_cast<ptrdiff_t>(i));
            }
        }
    }

    bool ClusterHzb::Record(CommandList& cmdList, D3D12_GPU_DESCRIPTOR_HANDLE depthSrv, uint32_t width, uint32_t height,
                            const float viewProj[16])
    {
        ID3D12GraphicsCommandList* cl = cmdList.Get();
        if (!IsInitialized() || !cl || depthSrv.ptr == 0 || width == 0 || height == 0 || !viewProj) {
            return false;
        }
        TickRetired();
        if (!EnsurePyramid(width, height)) {
            return false;
        }

        if (m_pyramidState != D3D12_RESOURCE_STATE_UNORDERED_ACCESS) {
            const D3D12_RESOURCE_BARRIER toUav = CD3DX12_RESOURCE_BARRIER::Transition(
                m_pyramidCompat->Get(), m_pyramidState, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            cl->ResourceBarrier(1, &toUav);
            m_pyramidState = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        }

        cl->SetComputeRootSignature(m_rootSignature.Get());
        cl->SetComputeRootDescriptorTable(1, depthSrv);
        cl->SetComputeRootUnorderedAccessView(2, m_pyramidCompat->GetGPUVirtualAddress());

        HzbLevelConstants constants{};
        constants.dstOffset = 0;
        constants.dstWidth = width;
        constants.dstHeight = height;
        cl->SetPipelineState(m_copyPso.Get());
        cl->SetComputeRoot32BitConstants(0, kHzbConstantCount, &constants, 0);
        cl->Dispatch(GroupCount(width), GroupCount(height), 1);

        RecordDownsampleAndFinish(cl, width, height, viewProj);
        return true;
    }

    bool ClusterHzb::RecordArraySlice(CommandList& cmdList, D3D12_GPU_DESCRIPTOR_HANDLE depthArraySrv, uint32_t arraySlice,
                                      uint32_t originX, uint32_t originY,
                                      uint32_t width, uint32_t height, uint32_t reduceShift, const float viewProj[16])
    {
        ID3D12GraphicsCommandList* cl = cmdList.Get();
        if (!IsInitialized() || !m_copyArrayPso || !cl || depthArraySrv.ptr == 0 || width == 0 || height == 0 ||
            !viewProj || reduceShift > 15u) {
            return false;
        }
        const uint32_t levelWidth = (std::max)(1u, width >> reduceShift);
        const uint32_t levelHeight = (std::max)(1u, height >> reduceShift);
        TickRetired();
        if (!EnsurePyramid(levelWidth, levelHeight)) {
            return false;
        }

        if (m_pyramidState != D3D12_RESOURCE_STATE_UNORDERED_ACCESS) {
            const D3D12_RESOURCE_BARRIER toUav = CD3DX12_RESOURCE_BARRIER::Transition(
                m_pyramidCompat->Get(), m_pyramidState, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            cl->ResourceBarrier(1, &toUav);
            m_pyramidState = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        }

        cl->SetComputeRootSignature(m_rootSignature.Get());
        cl->SetComputeRootDescriptorTable(3, depthArraySrv);
        cl->SetComputeRootUnorderedAccessView(2, m_pyramidCompat->GetGPUVirtualAddress());

        HzbLevelConstants constants{};
        constants.srcWidth = width;
        constants.srcHeight = height;
        constants.dstOffset = 0;
        constants.dstWidth = levelWidth;
        constants.dstHeight = levelHeight;
        constants.arraySlice = arraySlice;
        constants.reduceShift = reduceShift;
        constants.srcOriginX = originX;
        constants.srcOriginY = originY;
        cl->SetPipelineState(m_copyArrayPso.Get());
        cl->SetComputeRoot32BitConstants(0, kHzbConstantCount, &constants, 0);
        cl->Dispatch(GroupCount(levelWidth), GroupCount(levelHeight), 1);

        RecordDownsampleAndFinish(cl, width, height, viewProj);
        return true;
    }

    void ClusterHzb::RecordDownsampleAndFinish(ID3D12GraphicsCommandList* cl, uint32_t srcWidth, uint32_t srcHeight,
                                               const float viewProj[16])
    {
        uint32_t totalFloats = 0;
        const std::vector<Culling::GpuHzbLevel> layout = Culling::GpuHzbBuilder::ComputeLayout(m_width, m_height, totalFloats);

        HzbLevelConstants constants{};
        const D3D12_RESOURCE_BARRIER uavBarrier = CD3DX12_RESOURCE_BARRIER::UAV(m_pyramidCompat->Get());
        cl->SetPipelineState(m_downsamplePso.Get());
        for (size_t i = 1; i < layout.size(); ++i) {
            cl->ResourceBarrier(1, &uavBarrier);
            constants.srcOffset = layout[i - 1].offset;
            constants.srcWidth = layout[i - 1].width;
            constants.srcHeight = layout[i - 1].height;
            constants.dstOffset = layout[i].offset;
            constants.dstWidth = layout[i].width;
            constants.dstHeight = layout[i].height;
            cl->SetComputeRoot32BitConstants(0, kHzbConstantCount, &constants, 0);
            cl->Dispatch(GroupCount(layout[i].width), GroupCount(layout[i].height), 1);
        }

        const D3D12_RESOURCE_BARRIER toSrv = CD3DX12_RESOURCE_BARRIER::Transition(
            m_pyramidCompat->Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        cl->ResourceBarrier(1, &toSrv);
        m_pyramidState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;

        std::memcpy(m_viewProj, viewProj, sizeof(m_viewProj));
        m_srcWidth = srcWidth;
        m_srcHeight = srcHeight;
        m_recorded = true;
    }

    D3D12_GPU_VIRTUAL_ADDRESS ClusterHzb::GetPyramidVA() const
    {
        return (m_pyramidCompat && m_pyramidCompat->IsValid()) ? m_pyramidCompat->GetGPUVirtualAddress() : 0u;
    }
}
