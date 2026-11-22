// ReflectionProbeCapture.cpp
// RP-1/RP-2: the capture cube, the prefilter cube array, their descriptors, and the six-face capture sequence.
#include "Renderer/GI/ReflectionProbeCapture.h"

#include "Foundation/Tools/DebugOutput.h"

#include "d3dx12.h"

#include <algorithm>
#include <vector>

namespace SasamiEngine::Render
{
    namespace
    {
        constexpr DXGI_FORMAT PROBE_FORMAT = DXGI_FORMAT_R16G16B16A16_FLOAT;
        constexpr D3D12_RESOURCE_STATES READABLE =
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;

        bool IsPowerOfTwo(uint32_t value)
        {
            return value != 0 && (value & (value - 1)) == 0;
        }

        UINT MipCountOf(UINT size)
        {
            UINT mips = 1;
            while (size > 1) {
                size >>= 1;
                ++mips;
            }
            return mips;
        }

        D3D12_RESOURCE_BARRIER ProbeTransition(Resource& resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after,
                                          UINT subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES)
        {
            return CD3DX12_RESOURCE_BARRIER::Transition(resource.Get(), before, after, subresource);
        }
    }

    bool ReflectionProbeCapture::Initialize(IRHIDevice& device, SrvAllocFn srvAlloc, DescriptorHeap* srvHeap)
    {
        m_device = &device;
        m_srvAlloc = std::move(srvAlloc);
        m_srvHeap = srvHeap;
        CpuDescriptorHandle cpu{};
        if (!m_srvAlloc || !m_srvAlloc(1, cpu, m_nullCubeSrv)) {
            m_device = nullptr;
            return false;
        }
        Resource nullResource;
        D3D12_SHADER_RESOURCE_VIEW_DESC desc = {};
        desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        desc.Format = PROBE_FORMAT;
        desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
        desc.TextureCubeArray.MipLevels = 1;
        desc.TextureCubeArray.NumCubes = 1;
        m_device->CreateShaderResourceView(nullResource, &desc, cpu);
        return true;
    }

    bool ReflectionProbeCapture::Begin(uint32_t slot, uint32_t faceSize)
    {
        if (!m_device || m_capturing || slot >= MAX_SLOTS) {
            return false;
        }
        if (!IsPowerOfTwo(faceSize) || faceSize < 16 || faceSize > 512) {
            DebugLog("ReflectionProbeCapture::Begin: faceSize must be a power of two in 16..512.\n");
            return false;
        }
        if (!m_filter.IsReady() && !m_filter.Initialize(*m_device)) {
            return false;
        }
        if (!EnsureResources(faceSize)) {
            DebugLog("ReflectionProbeCapture::Begin: cube creation failed.\n");
            ReleaseResources();
            return false;
        }
        m_capturing = true;
        m_slot = slot;
        m_face = 0;
        return true;
    }

    bool ReflectionProbeCapture::EnsureResources(UINT faceSize)
    {
        if (faceSize == m_faceSize && m_captureCube.IsValid() && m_prefilterCube.IsValid()) {
            return true;
        }
        m_device->WaitForGPU();
        ReleaseResources();
        m_faceSize = faceSize;
        m_captureMips = MipCountOf(faceSize);

        const auto create = [this](UINT16 mips, UINT16 layers, D3D12_RESOURCE_STATES state, const wchar_t* name,
                                   Resource& out) {
            D3D12_RESOURCE_DESC desc = {};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            desc.Width = m_faceSize;
            desc.Height = m_faceSize;
            desc.DepthOrArraySize = layers;
            desc.MipLevels = mips;
            desc.Format = PROBE_FORMAT;
            desc.SampleDesc.Count = 1;
            desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
            desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            const CD3DX12_HEAP_PROPERTIES heap(D3D12_HEAP_TYPE_DEFAULT);
            out.Reset();
            if (FAILED(m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, state, nullptr, out))) {
                return false;
            }
            if (out.Get()) {
                out.Get()->SetName(name);
            }
            return true;
        };
        // The capture cube rests in COPY_DEST (Finish puts it back), the prefilter cube in shader-read.
        if (!create(static_cast<UINT16>(m_captureMips), 6, D3D12_RESOURCE_STATE_COPY_DEST, L"reflectionProbeCaptureCube",
                    m_captureCube) ||
            !create(static_cast<UINT16>(PREFILTER_MIPS), static_cast<UINT16>(6 * MAX_SLOTS), READABLE,
                    L"reflectionProbePrefilterCubeArray", m_prefilterCube)) {
            return false;
        }
        return CreateDescriptors();
    }

    void ReflectionProbeCapture::ReleaseResources()
    {
        m_captureCube.Reset();
        m_prefilterCube.Reset();
        m_faceSize = 0;
        m_captureMips = 0;
    }

    bool ReflectionProbeCapture::CreateDescriptors()
    {
        ID3D12Device* nativeDevice = m_device->GetDevice();
        if (!nativeDevice) {
            return false;
        }
        const UINT increment = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

        const auto cubeSrv = [this](Resource& resource, UINT mips, CpuDescriptorHandle cpu) {
            D3D12_SHADER_RESOURCE_VIEW_DESC desc = {};
            desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            desc.Format = PROBE_FORMAT;
            desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
            desc.TextureCube.MipLevels = mips;
            m_device->CreateShaderResourceView(resource, &desc, cpu);
        };

        // Prefilter kernel table t0..t3: t0-t2 (the sky LUTs) are not read; null Texture2D views keep it valid.
        CpuDescriptorHandle tableCpu{};
        if (!m_srvAlloc(4, tableCpu, m_captureCubeTable)) {
            return false;
        }
        for (UINT i = 0; i < 3; ++i) {
            Resource nullResource;
            D3D12_SHADER_RESOURCE_VIEW_DESC desc = {};
            desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            desc.Format = PROBE_FORMAT;
            desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            desc.Texture2D.MipLevels = 1;
            m_device->CreateShaderResourceView(nullResource, &desc,
                                               CpuDescriptorHandle{ tableCpu.ptr + static_cast<SIZE_T>(i) * increment });
        }
        cubeSrv(m_captureCube, m_captureMips, CpuDescriptorHandle{ tableCpu.ptr + static_cast<SIZE_T>(3) * increment });

        CpuDescriptorHandle cpu{};
        if (!m_srvAlloc(1, cpu, m_prefilterSrv)) {
            return false;
        }
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC desc = {};
            desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            desc.Format = PROBE_FORMAT;
            desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
            desc.TextureCubeArray.MipLevels = PREFILTER_MIPS;
            desc.TextureCubeArray.NumCubes = MAX_SLOTS;
            m_device->CreateShaderResourceView(m_prefilterCube, &desc, cpu);
        }

        for (UINT m = 0; m + 1 < m_captureMips; ++m) {
            if (!m_srvAlloc(1, cpu, m_captureMipSrv[m])) {
                return false;
            }
            D3D12_SHADER_RESOURCE_VIEW_DESC desc = {};
            desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            desc.Format = PROBE_FORMAT;
            desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
            desc.Texture2DArray.MostDetailedMip = m;
            desc.Texture2DArray.MipLevels = 1;
            desc.Texture2DArray.ArraySize = 6;
            m_device->CreateShaderResourceView(m_captureCube, &desc, cpu);
        }

        const auto arrayUav = [this, nativeDevice](Resource& resource, UINT mip, UINT firstSlice,
                                                   GpuDescriptorHandle& outGpu) {
            CpuDescriptorHandle uavCpu{};
            if (!m_srvAlloc(1, uavCpu, outGpu)) {
                return false;
            }
            D3D12_UNORDERED_ACCESS_VIEW_DESC desc{};
            desc.Format = PROBE_FORMAT;
            desc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
            desc.Texture2DArray.MipSlice = mip;
            desc.Texture2DArray.FirstArraySlice = firstSlice;
            desc.Texture2DArray.ArraySize = 6;
            nativeDevice->CreateUnorderedAccessView(resource.Get(), nullptr, &desc, uavCpu);
            return true;
        };
        for (UINT m = 1; m < m_captureMips; ++m) {
            if (!arrayUav(m_captureCube, m, 0, m_captureMipUav[m])) {
                return false;
            }
        }
        for (UINT slot = 0; slot < MAX_SLOTS; ++slot) {
            for (UINT m = 0; m < PREFILTER_MIPS; ++m) {
                if (!arrayUav(m_prefilterCube, m, slot * 6, m_prefilterMipUav[slot][m])) {
                    return false;
                }
            }
        }
        return true;
    }

    bool ReflectionProbeCapture::CopyFace(CommandList* cmdList, ID3D12Resource* sceneColor, UINT width, UINT height)
    {
        if (!m_capturing) {
            return false;
        }
        if (!cmdList || !sceneColor || width != m_faceSize || height != m_faceSize) {
            m_capturing = false;
            return false;
        }
        D3D12_RESOURCE_BARRIER toSource =
            CD3DX12_RESOURCE_BARRIER::Transition(sceneColor, READABLE, D3D12_RESOURCE_STATE_COPY_SOURCE);
        cmdList->ResourceBarrier(1, &toSource);
        const CD3DX12_TEXTURE_COPY_LOCATION dst(m_captureCube.Get(), D3D12CalcSubresource(0, m_face, 0, m_captureMips, 6));
        const CD3DX12_TEXTURE_COPY_LOCATION src(sceneColor, 0);
        cmdList->Get()->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
        D3D12_RESOURCE_BARRIER back =
            CD3DX12_RESOURCE_BARRIER::Transition(sceneColor, D3D12_RESOURCE_STATE_COPY_SOURCE, READABLE);
        cmdList->ResourceBarrier(1, &back);

        ++m_face;
        if (m_face == 6) {
            Finish(cmdList);
            m_capturing = false;
            ++m_captureCount;
        }
        return true;
    }

    void ReflectionProbeCapture::Finish(CommandList* cmdList)
    {
        if (m_srvHeap) {
            DescriptorHeap* heaps[] = { m_srvHeap };
            cmdList->SetDescriptorHeaps(1, heaps);
        }

        // Capture cube mip chain: mip m-1 (read) -> mip m (UAV), as AtmosphereSkyGenerator does for the sky cube.
        D3D12_RESOURCE_BARRIER toUav = ProbeTransition(m_captureCube, D3D12_RESOURCE_STATE_COPY_DEST,
                                                  D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        cmdList->ResourceBarrier(1, &toUav);
        for (UINT m = 1; m < m_captureMips; ++m) {
            std::vector<D3D12_RESOURCE_BARRIER> barriers;
            barriers.reserve(7);
            barriers.push_back(CD3DX12_RESOURCE_BARRIER::UAV(m_captureCube.Get()));
            for (UINT face = 0; face < 6; ++face) {
                barriers.push_back(ProbeTransition(m_captureCube, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                                              D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                                              D3D12CalcSubresource(m - 1, face, 0, m_captureMips, 6)));
            }
            cmdList->ResourceBarrier(static_cast<UINT>(barriers.size()), barriers.data());
            const UINT dst = (std::max)(1u, m_faceSize >> m);
            const UINT src = (std::max)(1u, m_faceSize >> (m - 1));
            m_filter.Downsample(cmdList, m_captureMipSrv[m - 1], m_captureMipUav[m], dst, src);
        }
        {
            std::vector<D3D12_RESOURCE_BARRIER> barriers;
            barriers.push_back(CD3DX12_RESOURCE_BARRIER::UAV(m_captureCube.Get()));
            for (UINT face = 0; face < 6; ++face) {
                barriers.push_back(ProbeTransition(m_captureCube, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                                              D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                                              D3D12CalcSubresource(m_captureMips - 1, face, 0, m_captureMips, 6)));
            }
            barriers.push_back(ProbeTransition(m_prefilterCube, READABLE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS));
            cmdList->ResourceBarrier(static_cast<UINT>(barriers.size()), barriers.data());
        }

        // GGX prefilter into layer m_slot: mip m has roughness m / (PREFILTER_MIPS - 1), sampled from every
        // capture mip. The whole array goes to UAV; the other layers are not written.
        for (UINT m = 0; m < PREFILTER_MIPS; ++m) {
            const UINT size = (std::max)(1u, m_faceSize >> m);
            const float roughness = static_cast<float>(m) / static_cast<float>(PREFILTER_MIPS - 1);
            m_filter.Prefilter(cmdList, m_captureCubeTable, m_prefilterMipUav[m_slot][m], size, roughness, PREFILTER_SAMPLES,
                               m_captureMips, m_faceSize);
        }

        D3D12_RESOURCE_BARRIER rest[2] = {
            ProbeTransition(m_prefilterCube, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, READABLE),
            ProbeTransition(m_captureCube, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST),
        };
        cmdList->ResourceBarrier(2, rest);
    }
}
