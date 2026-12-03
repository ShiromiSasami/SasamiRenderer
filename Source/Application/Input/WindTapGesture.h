#pragma once

#include "Common/Simulation/DynamicWindSources.h"

namespace SasamiEngine::Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
}
namespace SasamiEngine { using namespace Application; }

namespace SasamiEngine::Application::Input
{
    enum class WindTapHit
    {
        None,     // no valid view
        Water,    // the plane y = fluid surface height
        Object,   // a static model triangle in front of the water
        Fallback, // nothing hit at any distance (sky): 10 m along the ray
    };

    // Where a tap at client pixel (x, y) puts a wind source: the nearest of the water plane and the
    // static model triangles along the view ray (skinned models are not tested). On the water the
    // point is raised by `lift`; on an object it is pulled back toward the camera by `lift`.
    // outRayDir is the unit view ray through the pixel.
    WindTapHit ResolveWindTapPoint(ApplicationCore& app, float clientX, float clientY, float lift, float outPoint[3],
                                   float outRayDir[3]);
    const char* ToString(WindTapHit hit);

    // Left press / drag in the view turns into one DynamicWindSource. Call Update once per frame
    // from an ImGui overlay callback (it reads the ImGui mouse state).
    class WindTapGesture
    {
    public:
        struct Settings
        {
            float radius = 1.5f;
            float speed = 6.0f;
            float lifetime = 2.0f;
            float lift = 0.4f;
            float maxDragScale = 3.0f;
        };

        Settings& GetSettings() { return m_settings; }
        const Settings& GetSettings() const { return m_settings; }

        void SetArmed(bool armed);
        bool IsArmed() const { return m_armed; }

        // True when a gesture finished this frame and `out` holds the source to add.
        bool Update(ApplicationCore& app, Common::Simulation::DynamicWindSource& out);

        bool IsDragging() const { return m_dragging; }
        const float* PressPoint() const { return m_pressPoint; }
        const float* CurrentPoint() const { return m_currentPoint; }

    private:
        Settings m_settings;
        bool m_armed = false;
        bool m_dragging = false;
        float m_pressScreen[2] = {0.0f, 0.0f};
        WindTapHit m_pressHit = WindTapHit::None;
        float m_pressPoint[3] = {0.0f, 0.0f, 0.0f};
        float m_currentPoint[3] = {0.0f, 0.0f, 0.0f};
        float m_tapDirection[3] = {0.0f, 0.0f, 1.0f};
    };
}
