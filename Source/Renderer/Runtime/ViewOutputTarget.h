#pragma once

#include <d3d12.h>
#include <wrl.h>
#include "Renderer/RHI/GraphicsDevice.h"

namespace SasamiEngine::inline Renderer::Runtime
{
    // View framework V2: the colour target a view is rendered into when the editor shows the view
    // inside a dock area instead of the frame owning the whole window. While it is active the
    // RenderTargetPool hands it out as the frame's "back buffer" (GetBackBufferResource/Rtv), so
    // every pass that used to finish in the swap chain buffer (tone map, FXAA, light shafts, lens
    // flare, SWRT copy, scene-colour history) writes here instead, at the view's size. The swap chain
    // buffer then only receives the UI, which samples this texture as an ImGui image.
    // States: it rests in COMMON (== PRESENT, the state the frame code assumes for the back buffer);
    // the renderer moves it to PIXEL_SHADER_RESOURCE around the UI draw. DX12 only.
    class ViewOutputTarget
    {
    public:
        // (Re)creates the texture when size or format changed. Returns false on failure.
        bool Ensure(ID3D12Device* device, UINT width, UINT height, DXGI_FORMAT format);
        void Release();

        bool IsValid() const { return m_texture.IsValid(); }
        const Resource& Texture() const { return m_texture; }
        ID3D12Resource* Get() const { return m_texture.Get(); }
        CpuDescriptorHandle Rtv() const { return m_rtv; }
        DXGI_FORMAT Format() const { return m_format; }
        UINT Width() const { return m_width; }
        UINT Height() const { return m_height; }
        // Bumped whenever the texture is replaced, so a UI-side SRV can be rebuilt.
        unsigned Generation() const { return m_generation; }

    private:
        Resource m_texture;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_rtvHeap;
        CpuDescriptorHandle m_rtv{};
        UINT m_width = 0;
        UINT m_height = 0;
        DXGI_FORMAT m_format = DXGI_FORMAT_UNKNOWN;
        unsigned m_generation = 0;
    };
}

namespace SasamiEngine::inline Renderer { using namespace Runtime; }
