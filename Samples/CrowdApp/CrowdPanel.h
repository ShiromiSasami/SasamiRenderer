#pragma once

#include <cstdint>
#include <string>

namespace SasamiEngine::App
{
    class ApplicationCore;
}

namespace SasamiEngine::Sample::Crowd
{
    using SasamiEngine::App::ApplicationCore;

    // "Crowd" tab: the VAT Fox crowd of Render::Crowd::CrowdSystem (the same system the crowd.*
    // debug commands drive). Spawns the start-up crowd once the renderer is ready, then exposes
    // count, update mode, culling, LOD distances and shadow casting. DX12 only: on other backends
    // the crowd system is never initialized and the tab says so.
    class CrowdPanel
    {
    public:
        // Spawns `initialCount` agents on the first Tick after the crowd system is ready.
        void Configure(uint32_t initialCount, float halfExtent);
        void Tick(ApplicationCore& app);
        void Draw(ApplicationCore& app);

    private:
        bool Respawn(ApplicationCore& app);

        int m_count = 0;
        float m_halfExtent = 30.0f;
        int m_seed = 1;
        float m_height = 1.0f;
        bool m_spawnPending = false;
        std::string m_lastResult;
        std::string m_visibleText;
    };
}
