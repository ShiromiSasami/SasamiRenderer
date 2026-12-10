#pragma once

#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"
#include "Renderer/Scene/ClusteredDecals.h"

#include <cstddef>
#include <vector>

namespace SasamiEngine::inline Renderer
{
    // Deferred (volume) decals: after every GBuffer writer and before SSAO / lighting, each decal draws its box
    // and blends into GBufferAlbedo / GBufferNormal / GBufferMaterial at the opaque surface under the pixel
    // (Persson 2011 "Volume Decals"). Translucent surfaces get no decal (they are not in the GBuffer); the
    // clustered forward decals (ClusteredDecals.h) cover them. The pass also owns the decal list that
    // the clustered mode reads. Inserted only while enabled.
    // The PSO exists on the DX12 path only (debt: no DX11 / Vulkan / OpenGL GBuffer).
    class DeferredDecalRenderPass : public IRenderPass
    {
    public:
        // Each decal takes one camera CB slot (RendererCameraBudget.cpp reserves this many).
        static constexpr size_t kMaxDecals = 32;

        std::string_view Tag() const override { return "DeferredDecal"; }
        std::string_view PhaseTag() const override { return "Scene"; }
        void BuildRequirements(RenderPassRequirementBuilder& builder) const override;
        void Setup(RenderGraphBuilder& builder) const override;
        bool Execute(const RenderPassContextView& context) const override;

        bool IsEnabled() const { return m_enabled; }
        void SetEnabled(bool enabled) { m_enabled = enabled; }
        // false once kMaxDecals are placed.
        bool AddDecal(const DecalDesc& decal);
        void ClearDecals() { m_decals.clear(); }
        const std::vector<DecalDesc>& GetDecals() const { return m_decals; }

    private:
        bool m_enabled = false;
        std::vector<DecalDesc> m_decals;
    };
}
