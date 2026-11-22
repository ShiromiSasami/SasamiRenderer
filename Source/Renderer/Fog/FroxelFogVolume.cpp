#include "Renderer/Fog/FroxelFogVolume.h"

#include "Renderer/Resources/SrvDescriptorAllocator.h"
#include "Foundation/Tools/DebugOutput.h"
#include "d3dx12.h"

namespace SasamiEngine::Render
{
    bool FroxelFogVolume::Initialize(IRHIDevice& device, SrvDescriptorAllocator& allocator)
    {
        if (IsInitialized()) {
            return true;
        }
        ID3D12Device* native = device.GetDevice();
        if (device.GetRhiBackendApi() != RhiBackendApi::DirectX12 || native == nullptr) {
            return false;
        }

        D3D12_RESOURCE_DESC desc = {};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE3D;
        desc.Width = WIDTH;
        desc.Height = HEIGHT;
        desc.DepthOrArraySize = static_cast<UINT16>(SLICES);
        desc.MipLevels = 1;
        desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        desc.SampleDesc.Count = 1;
        desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        const CD3DX12_HEAP_PROPERTIES heap(D3D12_HEAP_TYPE_DEFAULT);
        if (FAILED(device.CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                  D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, m_texture))) {
            DebugLog("FroxelFogVolume::Initialize: CreateCommittedResource failed.\n");
            return false;
        }
        m_texture.Get()->SetName(L"froxelFogVolume");

        CpuDescriptorHandle cpu{};
        GpuDescriptorHandle gpu{};
        if (!allocator.Allocate(2, cpu, gpu)) {
            DebugLog("FroxelFogVolume::Initialize: descriptor allocation failed.\n");
            m_texture.Reset();
            return false;
        }
        const UINT increment = device.GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = desc.Format;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Texture3D.MipLevels = 1;
        native->CreateShaderResourceView(m_texture.Get(), &srv, cpu);

        D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
        uav.Format = desc.Format;
        uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE3D;
        uav.Texture3D.WSize = SLICES;
        D3D12_CPU_DESCRIPTOR_HANDLE uavCpu = cpu;
        uavCpu.ptr += increment;
        native->CreateUnorderedAccessView(m_texture.Get(), nullptr, &uav, uavCpu);

        m_srvGpu = gpu;
        m_uavGpu = gpu;
        m_uavGpu.ptr += increment;
        return true;
    }
}
