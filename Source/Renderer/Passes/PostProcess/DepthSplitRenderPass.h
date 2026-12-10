#pragma once

#include "Renderer/Settings/RenderSettings.h"
#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Resources/RenderPipelineStateCache.h"
#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"

namespace SasamiEngine::inline Renderer
{
    // Split view (DepthSplit_PS.hlsl): the finished image stays left of a vertical divider and one
    // GBuffer input of the same frame (SplitViewMode: depth, albedo, normal, ...) shows right of it.
    // One fullscreen draw clipped by a scissor that starts at the divider, so no back-buffer copy is
    // needed.
    //
    // Runs last in the "PostProcess" phase (after Watercolor). Scene depth is read through the shared
    // root signature's t11 table (root 11), as in WatercolorRenderPass, and the selected GBuffer
    // target through t0 (root 0). DX12 only (native DX11 / Vulkan / OpenGL frames do not run it):
    // DX12-only debt.
    class DepthSplitRenderPass : public IRenderPass
    {
    public:
        std::string_view Tag() const override { return "DepthSplit"; }
        std::string_view PhaseTag() const override { return "PostProcess"; }
        void BuildRequirements(RenderPassRequirementBuilder& builder) const override;
        void Setup(RenderGraphBuilder& builder) const override;
        bool Execute(const RenderPassContextView& context) const override;

        // position: divider x as a fraction of the output width (0..1); range: view distance shown black.
        void SetSettings(bool enabled, SplitViewMode view, float position, float range, float nearClip, float farClip)
        {
            m_enabled = enabled;
            m_view = view;
            m_position = position;
            m_range = range;
            m_nearClip = nearClip;
            m_farClip = farClip;
        }
        void SetBackBufferResource(ID3D12Resource* backBuffer) { m_backBufferResource = backBuffer; }

    private:
        bool m_enabled = false;
        SplitViewMode m_view = SplitViewMode::Depth;
        float m_position = 0.5f;
        float m_range = 50.0f;
        float m_nearClip = 0.1f;
        float m_farClip = 1000.0f;
        ID3D12Resource* m_backBufferResource = nullptr;
    };
}
