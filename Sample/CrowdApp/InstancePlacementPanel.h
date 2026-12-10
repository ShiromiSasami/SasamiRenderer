#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
    class StaticModel;
}

namespace SasamiEngine::Sample::Crowd
{
    using SasamiEngine::Application::ApplicationCore;
    using SasamiEngine::Application::StaticModel;
    class CrowdTerrain;

    // "Instances" tab: many copies of one static model on a single StaticModel through
    // MeshComponent::SetInstanceTransforms, placed by the same functions as scene.scatter
    // (ScatterByDensity) and scene.spline (PlaceAlongSpline). The scatter density is a procedural
    // image (radial falloff times value noise) so the sample needs no density file.
    class InstancePlacementPanel
    {
    public:
        // Placed instances are lifted onto `terrain` (must outlive the panel); null keeps y = 0.
        void SetTerrain(const CrowdTerrain* terrain) { m_terrain = terrain; }
        void Draw(ApplicationCore& app);

    private:
        enum class Layout { Scatter, Spline };

        void Place(ApplicationCore& app, Layout layout);
        void ClearPlaced(ApplicationCore& app);
        // Pointers of models we created that are still in the app's lists (scene.load clears them).
        void DropStaleModels(ApplicationCore& app);

        const CrowdTerrain* m_terrain = nullptr;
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
