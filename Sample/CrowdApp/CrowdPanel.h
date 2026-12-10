#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
}

namespace SasamiEngine::Sample::Crowd
{
    using SasamiEngine::Application::ApplicationCore;
    class CrowdTerrain;

    // "Crowd" tab: the VAT Fox crowd of Renderer::Crowd::CrowdSystem (the same system the crowd.*
    // debug commands drive). Spawns the start-up crowd once the renderer is ready, then exposes
    // count, update mode, culling, LOD distances and shadow casting. DX12 only: on other backends
    // the crowd system is never initialized and the tab says so.
    class CrowdPanel
    {
    public:
        // Spawns `initialCount` agents on the first Tick after the crowd system is ready.
        // With `terrain`, its heights go to the crowd system right before that spawn, so the agents
        // are drawn standing on it (the simulation stays on y = 0). `terrain` must outlive the panel.
        void Configure(uint32_t initialCount, float halfExtent, const CrowdTerrain* terrain);
        void Tick(ApplicationCore& app);
        void Draw(ApplicationCore& app);
        // crowdapp.terrain [crowd=0|1]: reports the terrain; crowd=0 lets the crowd stand on y = 0
        // again (the on/off for comparing images), crowd=1 puts it back on the terrain.
        std::string TerrainCommand(ApplicationCore& app, const std::vector<std::string>& args);

    private:
        bool Respawn(ApplicationCore& app);
        bool UploadGround(ApplicationCore& app, bool onTerrain, std::string& error);

        const CrowdTerrain* m_terrain = nullptr;
        int m_count = 0;
        float m_halfExtent = 30.0f;
        int m_seed = 1;
        float m_height = 1.0f;
        bool m_spawnPending = false;
        bool m_onTerrain = false;
        std::string m_lastResult;
        std::string m_visibleText;
    };
}
