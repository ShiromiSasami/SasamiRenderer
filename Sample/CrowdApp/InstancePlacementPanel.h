#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
    class StaticModel;
}

namespace SasamiEngine::Sample::Crowd
{
    using SasamiEngine::Application::ApplicationCore;
    using SasamiEngine::Application::StaticModel;

    // "Instances" tab: many copies of one static model on a single StaticModel through
    // MeshComponent::SetInstanceTransforms, placed by the same functions as scene.scatter
    // (ScatterByDensity) and scene.spline (PlaceAlongSpline). The scatter density is a procedural
    // image (radial falloff times value noise) so the sample needs no density file.
    class InstancePlacementPanel
    {
    public:
        void Draw(ApplicationCore& app);

    private:
        enum class Layout { Scatter, Spline };

        void Place(ApplicationCore& app, Layout layout);
        void ClearPlaced(ApplicationCore& app);
        // Pointers of models we created that are still in the app's lists (scene.load clears them).
        void DropStaleModels(ApplicationCore& app);

        int m_modelIndex = 0;
        int m_count = 20000;
        float m_halfExtent = 40.0f;
        float m_scaleMin = 0.8f;
        float m_scaleMax = 1.4f;
        float m_spacing = 0.6f;
        float m_width = 1.5f;
        int m_seed = 7;
        std::vector<StaticModel*> m_models;
        std::string m_lastResult;
    };
}
