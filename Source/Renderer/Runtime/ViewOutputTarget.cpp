#include "Renderer/Runtime/ViewOutputTarget.h"

#include "d3dx12.h"

namespace SasamiEngine::inline Renderer::Runtime
{
    bool ViewOutputTarget::Ensure(ID3D12Device* device, UINT width, UINT height, DXGI_FORMAT format)
    {
        if (m_texture.IsValid() && m_width == width && m_height == height && m_format == format) {
            return true;
        }
        Release();
        if (!device || width == 0 || height == 0) {
            return false;
        }
        if (!m_rtvHeap) {
            D3D12_DESCRIPTOR_HEAP_DESC heapDesc{};
            heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
            heapDesc.NumDescriptors = 1;
            if (FAILED(device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&m_rtvHeap)))) {
                return false;
            }
        }
        const CD3DX12_HEAP_PROPERTIES heap(D3D12_HEAP_TYPE_DEFAULT);
        const CD3DX12_RESOURCE_DESC desc = CD3DX12_RESOURCE_DESC::Tex2D(
            format, width, height, 1, 1, 1, 0, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
        D3D12_CLEAR_VALUE clear{};
        clear.Format = format;
        if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COMMON,
                                                   &clear, IID_PPV_ARGS(m_texture.GetAddressOf())))) {
            m_texture.Reset();
            return false;
        }
        m_texture->SetName(L"ViewOutput");
        m_rtv = m_rtvHeap->GetCPUDescriptorHandleForHeapStart();
        device->CreateRenderTargetView(m_texture.Get(), nullptr, m_rtv);
        m_width = width;
        m_height = height;
        m_format = format;
        m_generation++;
        return true;
    }

    void ViewOutputTarget::Release()
    {
        if (m_texture.IsValid()) {
            m_generation++;
        }
        m_texture.Reset();
        m_width = 0;
        m_height = 0;
    }
}
