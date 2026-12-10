#define NOMINMAX
#include "Renderer/VirtualGeometry/ClusterHzb.h"

#include <algorithm>
#include <cstring>
#include <string>

#include "d3dx12.h"
import Sasami.Common;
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

namespace SasamiEngine::inline Renderer
{
    ClusterHzb::~ClusterHzb()
    {
        Release();
    }

    bool ClusterHzb::Initialize(GraphicsDevice& device)
    {
        Release();
        m_device = &device;
        // The device keeps what it creates, so a retry on the same device reuses what already exists.
        if (m_pipelineDevice != &device) {
            m_pipelineDevice = &device;
            m_layout = {};
            m_rootSignature = nullptr;
            m_copyPso = nullptr;
            m_copyArrayPso = nullptr;
            m_downsamplePso = nullptr;
        }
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
        // Built through IRhiDevice; the device owns the root signature and PSOs, this class borrows them.
        // CreateRhiPipelineLayout makes one root parameter per binding, in this order.
        if (!m_rootSignature) {
            RhiBindingRangeDesc bindings[4]{};
            bindings[0].type = RhiBindingType::RootConstants;
            bindings[0].rootConstantCount = kHzbConstantCount;
            bindings[1].type = RhiBindingType::ShaderResource;
            bindings[2].type = RhiBindingType::UnorderedAccess;
            bindings[2].inlineRootDescriptor = true;
            bindings[2].bufferResource = true;
            bindings[3].type = RhiBindingType::ShaderResource;
            bindings[3].registerSpace = 1;
            RhiPipelineLayoutDesc layoutDesc{};
            layoutDesc.bindings = bindings;
            layoutDesc.bindingCount = 4;
            layoutDesc.allowInputAssembler = false;
            m_layout = m_device->CreateRhiPipelineLayout(layoutDesc);
            const RhiPipelineLayoutHandle bindableLayout =
                m_layout.IsValid() ? m_device->GetBindablePipelineLayoutHandle(m_layout) : RhiPipelineLayoutHandle{};
            if (!bindableLayout.IsValid()) {
                DebugLog("ClusterHzb: CreateRhiPipelineLayout failed.\n");
                return false;
            }
            m_rootSignature = reinterpret_cast<ID3D12RootSignature*>(static_cast<uintptr_t>(bindableLayout.id));
        }

        const std::string profile = "cs_" + ShaderCompilationService::ResolveEffectiveShaderModel(dev, "6_6");
        auto createPso = [&](const char* entry, ID3D12PipelineState*& outPso) {
            if (outPso) {
                return true;
            }
            std::vector<uint8_t> bytecode;
            if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc(
                    "ClusterHzb", kClusterHzbShaderPath, entry, profile.c_str(), bytecode)) {
                DebugLog((std::string("ClusterHzb: failed to compile ") + entry + "\n").c_str());
                return false;
            }
            RhiComputePipelineDesc desc{};
            desc.layout = m_layout;
            desc.shader.bytecode = bytecode.data();
            desc.shader.bytecodeSize = bytecode.size();
            desc.shader.entryPoint = entry;
            desc.shader.stage = RhiShaderStageFlags::Compute;
            const RhiPipelineHandle pipeline = m_device->CreateRhiComputePipeline(desc);
            const RhiPipelineHandle bindable =
                pipeline.IsValid() ? m_device->GetBindablePipelineHandle(pipeline) : RhiPipelineHandle{};
            if (!bindable.IsValid()) {
                DebugLog((std::string("ClusterHzb: CreateRhiComputePipeline failed for ") + entry + "\n").c_str());
                return false;
            }
            outPso = reinterpret_cast<ID3D12PipelineState*>(static_cast<uintptr_t>(bindable.id));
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

        cl->SetComputeRootSignature(m_rootSignature);
        cl->SetComputeRootDescriptorTable(1, depthSrv);
        cl->SetComputeRootUnorderedAccessView(2, m_pyramidCompat->GetGPUVirtualAddress());

        HzbLevelConstants constants{};
        constants.dstOffset = 0;
        constants.dstWidth = width;
        constants.dstHeight = height;
        cl->SetPipelineState(m_copyPso);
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

        cl->SetComputeRootSignature(m_rootSignature);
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
        cl->SetPipelineState(m_copyArrayPso);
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
        cl->SetPipelineState(m_downsamplePso);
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
