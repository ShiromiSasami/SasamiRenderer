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

    // "Foliage" tab and the crowdapp.foliage command (CA-2): trees, bushes and rocks on the height
    // field. One Poisson-disk set at the smallest species distance, species assigned by weight with
    // per-species minimum distances (AssignFoliageSpecies), then each species goes through
    // ApplyPlacementRules with the terrain as the surface (slope limit, tilt to the normal) and
    // becomes one StaticModel with instance transforms. Meshes are procedural (cone, sphere, box).
    class FoliagePanel
    {
    public:
        // `terrain` must outlive the panel (CrowdApp owns both).
        void SetTerrain(const CrowdTerrain* terrain) { m_terrain = terrain; }
        void Draw(ApplicationCore& app);
        // crowdapp.foliage selftest | place [seed=N] [extent=E] | clear
        std::string Command(ApplicationCore& app, const std::vector<std::string>& args);

    private:
        std::string Place(ApplicationCore& app);
        void Clear(ApplicationCore& app);
        void DropStaleModels(ApplicationCore& app);

        const CrowdTerrain* m_terrain = nullptr;
        float m_halfExtent = 40.0f;
        int m_seed = 3;
        std::vector<StaticModel*> m_models;
        std::string m_lastResult;
    };
}
