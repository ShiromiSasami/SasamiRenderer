#pragma once

#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"

#include <cstddef>
#include <vector>

namespace SasamiEngine::Renderer
{
    // One projected decal: a box at position, rotated by yaw (around world Y) then pitch (tilts the projection
    // axis toward the box's local Z), projecting along its local +Y. size is the full box extent in metres.
    struct DecalDesc
    {
        float position[3] = { 0.0f, 0.0f, 0.0f };
        float size[3] = { 1.0f, 1.0f, 1.0f };
        float yaw = 0.0f;   // radians
        float pitch = 0.0f; // radians; 0 projects onto floors (surfaces facing +Y), pi/2 at yaw 0 onto surfaces facing +Z
        int shape = 0;      // 0 paint splat (albedo + roughness), 1 dent (darkens the existing albedo + normal; color/roughness/metallic unused)
        float color[3] = { 0.8f, 0.1f, 0.1f }; // linear albedo
        float opacity = 1.0f;
        float roughness = 0.5f;
        float metallic = 0.0f;
        float normalStrength = 1.0f; // dent only
    };

    // Deferred (volume) decals: after every GBuffer writer and before SSAO / lighting, each decal draws its box
    // and blends into GBufferAlbedo / GBufferNormal / GBufferMaterial at the opaque surface under the pixel
    // (Persson 2011 "Volume Decals"). Translucent surfaces get no decal (they are not in the GBuffer); the
    // clustered forward decal, still to be written, is the method that covers them. Inserted only while enabled.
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

namespace SasamiEngine { using namespace Renderer; }
