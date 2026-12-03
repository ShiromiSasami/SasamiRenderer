#include "Renderer/Fog/FroxelFogVolume.h"

#include "Renderer/Resources/SrvDescriptorAllocator.h"
#include "Common/Tools/DebugOutput.h"
#include "d3dx12.h"

namespace SasamiEngine::Renderer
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
        Resource* const targets[3] = { &m_texture, &m_history[0], &m_history[1] };
        const wchar_t* const names[3] = { L"froxelFogVolume", L"froxelFogHistory0", L"froxelFogHistory1" };
        for (int i = 0; i < 3; ++i) {
            if (FAILED(device.CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                      D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, *targets[i]))) {
                DebugLog("FroxelFogVolume::Initialize: CreateCommittedResource failed.\n");
                m_texture.Reset();
                m_history[0].Reset();
                m_history[1].Reset();
                return false;
            }
            targets[i]->Get()->SetName(names[i]);
        }

        // Descriptors: [2i] SRV, [2i+1] UAV for volume i (0 = integrated, 1/2 = histories).
        CpuDescriptorHandle cpu{};
        GpuDescriptorHandle gpu{};
        if (!allocator.Allocate(6, cpu, gpu)) {
            DebugLog("FroxelFogVolume::Initialize: descriptor allocation failed.\n");
            m_texture.Reset();
            m_history[0].Reset();
            m_history[1].Reset();
            return false;
        }
        const UINT increment = device.GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = desc.Format;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Texture3D.MipLevels = 1;
        D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
        uav.Format = desc.Format;
        uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE3D;
        uav.Texture3D.WSize = SLICES;

        GpuDescriptorHandle srvs[3]{};
        GpuDescriptorHandle uavs[3]{};
        for (int i = 0; i < 3; ++i) {
            D3D12_CPU_DESCRIPTOR_HANDLE srvCpu = cpu;
            srvCpu.ptr += static_cast<SIZE_T>(increment) * (2 * i);
            D3D12_CPU_DESCRIPTOR_HANDLE uavCpu = srvCpu;
            uavCpu.ptr += increment;
            native->CreateShaderResourceView(targets[i]->Get(), &srv, srvCpu);
            native->CreateUnorderedAccessView(targets[i]->Get(), nullptr, &uav, uavCpu);
            srvs[i] = gpu;
            srvs[i].ptr += static_cast<UINT64>(increment) * (2 * i);
            uavs[i] = srvs[i];
            uavs[i].ptr += increment;
        }
        m_srvGpu = srvs[0];
        m_uavGpu = uavs[0];
        for (int i = 0; i < 2; ++i) {
            m_historySrv[i] = srvs[i + 1];
            m_historyUav[i] = uavs[i + 1];
        }
        return true;
    }
}
