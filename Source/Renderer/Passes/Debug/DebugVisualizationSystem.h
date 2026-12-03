#pragma once

#include <functional>
#include <memory>

namespace SasamiEngine::Renderer::RHI { class IRHIDevice; }

namespace SasamiEngine::Renderer
{
    class DebugProbeGridRenderPass;
    class IrradianceProbeGrid;

    // Owns the debug probe-grid visualization pass and its enable/radius state,
    // mirroring the "System" ownership pattern used by LightSystem.
    class DebugVisualizationSystem
    {
    public:
        using EnsureInsertedCallback = std::function<void()>;

        void Bind(std::shared_ptr<DebugProbeGridRenderPass> pass, EnsureInsertedCallback onEnable);
        bool Initialize(RHI::IRHIDevice& device, const IrradianceProbeGrid& probeGrid);

        bool IsEnabled() const;
        void SetEnabled(bool enabled);
        float GetProbeRadius() const;
        void SetProbeRadius(float radius);

        std::shared_ptr<DebugProbeGridRenderPass> GetPass() const { return m_pass; }

    private:
        std::shared_ptr<DebugProbeGridRenderPass> m_pass;
        EnsureInsertedCallback m_onEnable;
    };
}

// Same reason as the Foundation headers: the directive sits on
// SasamiEngine so that anything nested under it finds these names by enclosing-namespace lookup.
namespace SasamiEngine { using namespace Renderer; }
