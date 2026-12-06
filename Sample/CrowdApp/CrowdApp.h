#pragma once

#include "IApplication.h"
#include "Object/Camera.h"
#include "CrowdPanel.h"
#include "CrowdTerrain.h"
#include "FoliagePanel.h"
#include "InstancePlacementPanel.h"
#include "ParticleCharacterPanel.h"

#include <cstdint>
#include <vector>
#include <boost/signals2/connection.hpp>

namespace SasamiEngine::Sample::Crowd
{
    // Home of the crowd / mass-instancing work (Discord 2026-11-03): the VAT Fox crowd, scattered and
    // spline-placed static instances, foliage on the terrain, and the particle-character Fox. A value-noise
    // height-field ground (the crowd is drawn on it), a sun and an HDR sky; the tabs live in the "Crowd" window.
    class CrowdApp : public IApplication
    {
    public:
        void OnInit(ApplicationCore& app) override;
        void OnUpdate(ApplicationCore& app, float deltaTime) override;
        void OnRender(ApplicationCore& app) override;
        void OnShutdown(ApplicationCore& app) override;

    private:
        // scene.load (debug pipe) clears every object and brings its own camera.
        void RefreshCameraAfterSceneLoad(ApplicationCore& app);

        ApplicationCore* m_app = nullptr;
        std::vector<boost::signals2::scoped_connection> m_inputConnections;
        Camera* m_camera = nullptr;
        uint64_t m_sceneGeneration = 0;
        CrowdTerrain m_terrain;
        CrowdPanel m_crowdPanel;
        FoliagePanel m_foliagePanel;
        InstancePlacementPanel m_instancePanel;
        ParticleCharacterPanel m_particlePanel;
    };
}
