#include "WindTapGesture.h"
#include "ApplicationCore.h"
#include "Object/Camera.h"
#include "Common/Math/ViewProjection.h"
#include "Object/StaticModel.h"
#include "Common/Graphics/RenderCameraProxy.h"
#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace SasamiEngine::Application::Input
{
    namespace
    {
        constexpr float TAP_MAX_PIXELS = 6.0f;
        constexpr float FALLBACK_DISTANCE = 10.0f;

        bool MakeViewRay(ApplicationCore& app, float clientX, float clientY, float origin[3], float dir[3], float forwardXz[2])
        {
            const EngineViewport view = app.GetActiveView();
            if (!view.IsValid()) {
                return false;
            }
            float px = 0.0f;
            float py = 0.0f;
            view.ToViewPixels(clientX, clientY, px, py);
            const Common::Graphics::RenderCameraProxy proxy = view.BuildProxy();
            const float sx = 2.0f * px / view.width - 1.0f;
            const float sy = 1.0f - 2.0f * py / view.height;
            float viewRay[3] = {};
            Common::Math::PerspectiveViewRay(proxy.projection, sx, sy, viewRay);
            for (int i = 0; i < 3; ++i) {
                dir[i] = proxy.cameraForward[i] + viewRay[0] * proxy.cameraRight[i] + viewRay[1] * proxy.cameraUp[i];
            }
            const float len = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
            for (int i = 0; i < 3; ++i) {
                dir[i] /= len;
                origin[i] = proxy.cameraPosition[i];
            }
            const float fx = proxy.cameraForward[0];
            const float fz = proxy.cameraForward[2];
            const float fl = std::sqrt(fx * fx + fz * fz);
            forwardXz[0] = fl > 1e-4f ? fx / fl : 1.0f;
            forwardXz[1] = fl > 1e-4f ? fz / fl : 0.0f;
            return true;
        }

        // Ray parameter of the plane y = planeY, or maxT when the ray does not go down onto it.
        float PlaneT(const float origin[3], const float dir[3], float planeY, float maxT)
        {
            if (dir[1] < -1e-4f) {
                const float t = (planeY - origin[1]) / dir[1];
                if (t > 0.0f && t < maxT) {
                    return t;
                }
            }
            return maxT;
        }
    }

    WindTapHit ResolveWindTapPoint(ApplicationCore& app, float clientX, float clientY, float lift, float outPoint[3],
                                   float outRayDir[3])
    {
        float origin[3];
        float dir[3];
        float forwardXz[2];
        if (!MakeViewRay(app, clientX, clientY, origin, dir, forwardXz)) {
            return WindTapHit::None;
        }
        std::copy(dir, dir + 3, outRayDir);
        // Nearest of the water plane and any static model triangle, at any distance; only a ray that
        // hits neither (sky) lands FALLBACK_DISTANCE in front of the camera. Before, only the plane was
        // tested, so a tap on a wall or rock went through it, or stopped at 10 m inside it.
        constexpr float NO_HIT = (std::numeric_limits<float>::max)();
        WindTapHit kind = WindTapHit::Fallback;
        float t = PlaneT(origin, dir, app.GetFluidSurfaceHeight(), NO_HIT);
        if (t < NO_HIT) {
            kind = WindTapHit::Water;
        }
        for (StaticModel* model : app.GetStaticModels()) {
            float hitT = 0.0f;
            if (model && model->MeshComponentRef().IntersectRay(origin, dir, t, hitT)) {
                t = hitT;
                kind = WindTapHit::Object;
            }
        }
        if (kind == WindTapHit::Fallback) {
            t = FALLBACK_DISTANCE;
        }
        if (kind == WindTapHit::Object) {
            // Keep the source centre on the camera side of the surface it hit.
            const float back = (std::min)(lift, t * 0.5f);
            for (int i = 0; i < 3; ++i) {
                outPoint[i] = origin[i] + dir[i] * (t - back);
            }
        } else {
            for (int i = 0; i < 3; ++i) {
                outPoint[i] = origin[i] + dir[i] * t + (i == 1 ? lift : 0.0f);
            }
        }
        return kind;
    }

    const char* ToString(WindTapHit hit)
    {
        switch (hit) {
        case WindTapHit::Water: return "water";
        case WindTapHit::Object: return "object";
        case WindTapHit::Fallback: return "fallback";
        default: return "none";
        }
    }

    void WindTapGesture::SetArmed(bool armed)
    {
        m_armed = armed;
        if (!armed) {
            m_dragging = false;
        }
    }

    bool WindTapGesture::Update(ApplicationCore& app, Common::Simulation::DynamicWindSource& out)
    {
        if (!m_armed) {
            return false;
        }
        const ImGuiIO& io = ImGui::GetIO();

        if (!m_dragging) {
            if (io.WantCaptureMouse || !ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                return false;
            }
            m_pressHit = ResolveWindTapPoint(app, io.MousePos.x, io.MousePos.y, m_settings.lift, m_pressPoint, m_tapDirection);
            if (m_pressHit == WindTapHit::None) {
                return false;
            }
            m_dragging = true;
            m_pressScreen[0] = io.MousePos.x;
            m_pressScreen[1] = io.MousePos.y;
            std::copy(m_pressPoint, m_pressPoint + 3, m_currentPoint);
        } else {
            // The drag runs on the horizontal plane through the press point (no scene ray per frame).
            float origin[3];
            float dir[3];
            float forward[2];
            if (MakeViewRay(app, io.MousePos.x, io.MousePos.y, origin, dir, forward)) {
                const float t = PlaneT(origin, dir, m_pressPoint[1], (std::numeric_limits<float>::max)());
                if (t < (std::numeric_limits<float>::max)()) {
                    for (int i = 0; i < 3; ++i) {
                        m_currentPoint[i] = origin[i] + dir[i] * t;
                    }
                }
            }
        }
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            return false;
        }

        // Released: a tap blows along the view ray through the pressed pixel (so it blows down onto the
        // water when looking down at it), a drag along the drag on the horizontal plane.
        m_dragging = false;
        const float screenDx = io.MousePos.x - m_pressScreen[0];
        const float screenDy = io.MousePos.y - m_pressScreen[1];
        const float dx = m_currentPoint[0] - m_pressPoint[0];
        const float dz = m_currentPoint[2] - m_pressPoint[2];
        const float dragLength = std::sqrt(dx * dx + dz * dz);
        const bool tap = screenDx * screenDx + screenDy * screenDy < TAP_MAX_PIXELS * TAP_MAX_PIXELS || dragLength < 1e-3f;

        out = Common::Simulation::DynamicWindSource{};
        std::copy(m_pressPoint, m_pressPoint + 3, out.position);
        out.radius = m_settings.radius;
        out.lifetime = m_settings.lifetime;
        if (tap) {
            for (int i = 0; i < 3; ++i) {
                out.velocity[i] = m_tapDirection[i] * m_settings.speed;
            }
        } else {
            const float scale = std::clamp(dragLength / (std::max)(m_settings.radius, 1e-3f), 0.25f, m_settings.maxDragScale);
            const float speed = m_settings.speed * scale;
            out.velocity[0] = dx / dragLength * speed;
            out.velocity[2] = dz / dragLength * speed;
        }
        return true;
    }
}
