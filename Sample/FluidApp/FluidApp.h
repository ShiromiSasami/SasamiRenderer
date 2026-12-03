#pragma once

#include "IApplication.h"
#include "WindSourceOverlay.h"
#include "Application/Input/WindTapGesture.h"
#include "Object/Camera.h"
#include "Object/StaticModel.h"
#include <memory>
#include <string>
#include <vector>
#include <boost/signals2/connection.hpp>

namespace SasamiEngine::Sample::Fluid
{
    class FluidApp : public IApplication
    {
    public:
        void OnInit(ApplicationCore& app) override;
        void OnUpdate(ApplicationCore& app, float deltaTime) override;
        void OnRender(ApplicationCore& app) override;
        void OnShutdown(ApplicationCore& app) override;

    private:
        void DrawWaterTab(ApplicationCore& app);
        void DrawSmokeTab(ApplicationCore& app);
        void DrawWindTab(ApplicationCore& app);
        void DrawCameraWindowSection(ApplicationCore& app);
        void DrawBistroControls(ApplicationCore& app);
        void RegisterBistroCommand(ApplicationCore& app);
        bool LoadBistro(ApplicationCore& app, std::string& error);

        std::vector<boost::signals2::scoped_connection> m_inputConnections;
        Camera* m_camera = nullptr;
        StaticModel* m_bistroModel = nullptr;
        std::string m_bistroError;
        float m_smokeWindDir[3] = {1.0f, 0.0f, 0.0f};
        Application::Input::WindTapGesture m_windTap;
        WindSourceOverlay m_windOverlay;
        bool m_showCurrentArrows = true;
        // Camera window of the voxel wind (Wind tab), applied on the next "Wind around the camera" enable.
        float m_windVoxelSize = 0.5f;
        int m_windChunkVoxels = 32;
        int m_windRadius = 1;
        float m_windSpeed = 10.0f;
        float m_windYawDeg = 0.0f;   // 0 = +x, 90 = +z
        bool m_windBasis = true;     // WindFlowOverlaySettings::windBasis: speed/direction changes skip PCG
        std::string m_windMessage;

        float m_yaw   = 0.0f;
        float m_pitch = 0.2f;
        float m_camX  = 0.0f;
        float m_camY  = 2.5f;
        float m_camZ  = -10.0f;
    };
}
