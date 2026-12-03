#pragma once

#include "IUIRenderBackend.h"

#include <vector>
#include <wrl.h>
#include <d3d12.h>

#include "backends/imgui_impl_dx12.h"

#if RHI_DIRECTX12

namespace SasamiEngine::Application::UI
{
    // D3D12 half of the ImGui renderer backend. Owns the shader-visible SRV heap ImGui needs for
    // font/texture bindings and forwards frame calls to ImGui_ImplDX12.
    class UIRenderBackendDx12 final : public IUIRenderBackend
    {
    public:
        bool Initialize(const UIRenderBackendInitDesc& desc) override;
        void Shutdown() override;
        void NewFrame() override;
        void RenderDrawData(const Renderer::RhiOverlayFrameContext& context) override;
        bool IsInitialized() const override { return m_initialized; }
        uint64_t GetExternalTextureId(void* nativeResource, uint32_t format, unsigned generation, unsigned key) override;

    private:
        static void AllocateSrvDescriptorForImGui(ImGui_ImplDX12_InitInfo* info,
                                                  D3D12_CPU_DESCRIPTOR_HANDLE* outCpuHandle,
                                                  D3D12_GPU_DESCRIPTOR_HANDLE* outGpuHandle);
        static void FreeSrvDescriptorForImGui(ImGui_ImplDX12_InitInfo* info,
                                              D3D12_CPU_DESCRIPTOR_HANDLE cpuHandle,
                                              D3D12_GPU_DESCRIPTOR_HANDLE gpuHandle);
        void ResetSrvDescriptorAllocator(UINT descriptorCount);
        void AllocateSrvDescriptor(D3D12_CPU_DESCRIPTOR_HANDLE* outCpuHandle,
                                   D3D12_GPU_DESCRIPTOR_HANDLE* outGpuHandle);
        void FreeSrvDescriptor(D3D12_CPU_DESCRIPTOR_HANDLE cpuHandle,
                               D3D12_GPU_DESCRIPTOR_HANDLE gpuHandle);

        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_srvHeap;
        UINT m_srvDescriptorSize = 0;
        std::vector<UINT> m_freeSrvDescriptorIndices;
        bool m_initialized = false;

        // Two SRV slots for the external texture, alternated on every replacement, so the slot a
        // frame still in flight samples is never rewritten (replacements happen after a GPU wait,
        // which retires the frame before that one).
        static constexpr unsigned EXTERNAL_KEYS = 2;
        struct ExternalTexture
        {
            D3D12_CPU_DESCRIPTOR_HANDLE cpu[2] = {};
            D3D12_GPU_DESCRIPTOR_HANDLE gpu[2] = {};
            int slot = -1;
            void* resource = nullptr;
            unsigned generation = 0;
        };
        ExternalTexture m_external[EXTERNAL_KEYS];
    };
}

namespace SasamiEngine
{
    using namespace Application;
}

#endif // RHI_DIRECTX12
