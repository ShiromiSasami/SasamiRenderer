#pragma once

#include "IApplication.h"
#include "Object/Camera.h"
#include <memory>
#include <vector>
#include <boost/signals2/connection.hpp>

namespace SasamiEngine::Sample::Stylized
{
    // ShadingModel::StylizedPbr showcase: every surface is StylizedPbr, with the outline, the colour grade and the
    // sky gradient on one UI tab (the same settings as the stylized / stylized.grade / stylized.sky commands).
    class StylizedApp : public IApplication
    {
    public:
        void OnInit(ApplicationCore& app) override;
        void OnUpdate(ApplicationCore& app, float deltaTime) override;
        void OnRender(ApplicationCore& app) override;
        void OnShutdown(ApplicationCore& app) override;

    private:
        std::vector<boost::signals2::scoped_connection> m_inputConnections;
        Camera* m_camera = nullptr;

        float m_yaw   = 0.0f;
        float m_pitch = 0.3f;
        float m_camX  = 0.0f;
        float m_camY  = 2.0f;
        float m_camZ  = -4.2f;
    };
}
