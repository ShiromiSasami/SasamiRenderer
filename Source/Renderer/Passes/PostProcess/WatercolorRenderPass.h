#pragma once

#include "Renderer/Config/RenderSettings.h"
#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Resources/RenderPipelineStateCache.h"
#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"

#include <functional>

namespace SasamiEngine::Renderer
{
    // W1 watercolor stylization of the tone-mapped image (Watercolor_PS.hlsl): pigment density
    // (MNPR, Montesdeoca et al. 2017), edge darkening and paper granulation (Bousseau et al. 2006),
    // depth-aware colour bleeding and a paper base colour, all in one fullscreen draw.
    //
    // Runs last in the "PostProcess" phase (after light shafts, lens flare and FXAA), so FXAA does
    // not smooth the paper grain away. Same shape as FxaaRenderPass: the back buffer is copied into
    // a private texture first because it cannot be sampled while bound as the render target.
    // Scene depth is read through the shared root signature's t11 table (root 11).
    class WatercolorRenderPass : public IRenderPass
    {
    public:
        std::string_view Tag() const override { return "Watercolor"; }
        std::string_view PhaseTag() const override { return "PostProcess"; }
        void BuildRequirements(RenderPassRequirementBuilder& builder) const override;
        void Setup(RenderGraphBuilder& builder) const override;
        bool Execute(const RenderPassContextView& context) const override;

        using SrvAllocFn = std::function<bool(UINT count, CpuDescriptorHandle& outCpu, GpuDescriptorHandle& outGpu)>;

        // (Re)creates the private copy when the size or back-buffer format changes; the descriptor
        // is taken only once (the shared heap's allocator bumps). Nothing is allocated while the
        // effect is off.
        bool EnsureResources(GraphicsDevice& device, const SrvAllocFn& allocateSrv, UINT width, UINT height);

        void SetSettings(const WatercolorSettings& settings) { m_settings = settings; }
        void SetBackBufferResource(ID3D12Resource* backBuffer) { m_backBufferResource = backBuffer; }

    private:
        Resource m_inputCopyTexture;
        CpuDescriptorHandle m_inputCopySrvCpu{};
        GpuDescriptorHandle m_inputCopySrv{};
        bool m_srvAllocated = false;
        UINT m_width = 0;
        UINT m_height = 0;
        DXGI_FORMAT m_inputFormat = DXGI_FORMAT_UNKNOWN;
        WatercolorSettings m_settings{};
        ID3D12Resource* m_backBufferResource = nullptr;
    };
}

// Same reason as the Foundation headers: the directive sits on
// SasamiEngine so that anything nested under it finds these names by enclosing-namespace lookup.
namespace SasamiEngine { using namespace Renderer; }
