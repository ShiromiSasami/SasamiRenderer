#pragma once

#include <memory>
#include <optional>

namespace SasamiEngine::inline Renderer { class RayMarchRenderPass; }

namespace SasamiEngine::inline Application::Runtime
{
    class ApplicationCore;

    struct RayMarchSettings
    {
        float cloudCover;
        float cloudDensity;
        bool distanceHeatmap;
    };

    class RayMarchControls
    {
    public:
        void Install(ApplicationCore& app);
        std::optional<RayMarchSettings> GetSettings() const;
        void SetSettings(const RayMarchSettings& settings) const;

    private:
        std::weak_ptr<Renderer::RayMarchRenderPass> m_pass;
    };
}
