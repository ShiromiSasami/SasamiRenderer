#pragma once

#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Resources/RenderPipelineStateCache.h"
#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"

#include <functional>

namespace SasamiEngine::Renderer
{
    // Camera motion vectors at render size for temporal upscaling (Docs/Notes/temporal-upscaling-prereqs.md).
    // One fullscreen draw (MotionVector_PS) after the scene, before "PostProcess", into a private
    // R16G16B16A16_FLOAT target (RG = previous UV - current unjittered UV). TemporalUpscaler reads
    // it through GetTexture(). DX12-only (debt): the native backends
    // never run the render graph's DX12 passes.
    //
    // The renderer inserts it, sizes it and pushes the matrices once per frame
    // (RendererTemporalUpscale.cpp); while inactive it declares no resources and draws nothing.
    class MotionVectorRenderPass : public IRenderPass
    {
    public:
        static constexpr DXGI_FORMAT FORMAT = DXGI_FORMAT_R16G16B16A16_FLOAT;

        std::string_view Tag() const override { return "MotionVectors"; }
        std::string_view PhaseTag() const override { return "Scene"; }
        void BuildRequirements(RenderPassRequirementBuilder& builder) const override;
        void Setup(RenderGraphBuilder& builder) const override;
        bool Execute(const RenderPassContextView& context) const override;

        using SrvAllocFn = std::function<bool(UINT count, CpuDescriptorHandle& outCpu, GpuDescriptorHandle& outGpu)>;

        // (Re)creates the target when the size changes; one SRV slot from the shared heap is taken
        // once (the allocator bumps), same as FxaaRenderPass.
        bool EnsureResources(GraphicsDevice& device, const SrvAllocFn& allocateSrv, UINT width, UINT height);

        void SetActive(bool active) { m_active = active; }
        bool IsActive() const { return m_active; }

        // prevPV: previous frame unjittered; invPV: this frame jittered; jitterUv: this frame's jitter
        // in UV; historyValid false writes zero motion (first frame, resize, after a probe capture).
        void SetFrameData(const float prevPV[16], const float invPV[16], const float jitterUv[2], bool historyValid);

        GpuDescriptorHandle GetSrv() const { return m_srv; }
        // PIXEL_SHADER_RESOURCE outside Execute; TemporalUpscaler reads it.
        ID3D12Resource* GetTexture() const { return m_target.Get(); }
        UINT GetWidth() const { return m_width; }
        UINT GetHeight() const { return m_height; }

    private:
        Resource m_target;
        DescriptorHeap m_rtvHeap;
        CpuDescriptorHandle m_rtv{};
        CpuDescriptorHandle m_srvCpu{};
        GpuDescriptorHandle m_srv{};
        bool m_srvAllocated = false;
        UINT m_width = 0;
        UINT m_height = 0;
        bool m_active = false;
        float m_prevPV[16] = {};
        float m_invPV[16] = {};
        float m_params[4] = {};
    };
}

// Same reason as the Foundation headers: the directive sits on
// SasamiEngine so that anything nested under it finds these names by enclosing-namespace lookup.
namespace SasamiEngine { using namespace Renderer; }
