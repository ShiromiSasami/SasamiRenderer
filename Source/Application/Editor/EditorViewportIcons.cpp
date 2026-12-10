#include "Application/Editor/EditorViewportIcons.h"

#include "Application/ApplicationCore.h"
#include "Application/Debug/WindOverlayProjection.h"
#include "Application/Editor/EditorSelection.h"
#include "Application/Object/Camera.h"
#include "Application/Object/PointLight.h"
#include "Application/Object/SpotLight.h"
#include "Application/Viewport/EngineViewport.h"
#include "Renderer/Simulation/DynamicWindSources.h"
import Sasami.Common;
#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace SasamiEngine::inline Application::Editor
{
    namespace
    {
        constexpr ImU32 SELECTED_COLOR = IM_COL32(255, 170, 40, 255);
        constexpr ImU32 CAMERA_COLOR = IM_COL32(200, 200, 210, 220);
        constexpr ImU32 MAIN_CAMERA_COLOR = IM_COL32(120, 200, 255, 230);
        constexpr ImU32 WIND_COLOR = IM_COL32(120, 230, 255, 230);
        constexpr ImU32 SMOKE_COLOR = IM_COL32(190, 190, 190, 230);
        constexpr float ICON_RADIUS = 10.0f;
        constexpr float CAMERA_DOT_RADIUS = 6.0f;
        constexpr float FRUSTUM_DEPTH = 1.0f;
        constexpr float SPOT_ARROW_LENGTH = 1.0f;
        constexpr int CIRCLE_SEGMENTS = 48;
        constexpr float TWO_PI = 6.28318531f;

        // Everything one Draw needs to project into the view.
        struct IconCanvas
        {
            Renderer::RenderCameraProxy proxy;
            ImVec2 origin;
            ImVec2 size;
            ImDrawList* drawList = nullptr;

            bool Project(const float point[3], ImVec2& out) const
            {
                return Debug::ProjectToOverlay(proxy, origin, size, point, out);
            }

            // World segment a-b; dropped when either end is behind the camera.
            void Line(const float a[3], const float b[3], ImU32 color, float thickness) const
            {
                ImVec2 sa;
                ImVec2 sb;
                if (Project(a, sa) && Project(b, sb))
                {
                    drawList->AddLine(sa, sb, color, thickness);
                }
            }
        };

        ImU32 LightColor(const float rgb[3], int alpha)
        {
            auto channel = [](float v) { return static_cast<int>((std::min)((std::max)(v, 0.0f), 1.0f) * 255.0f); };
            return IM_COL32(channel(rgb[0]), channel(rgb[1]), channel(rgb[2]), alpha);
        }

        // Two unit vectors perpendicular to `dir` (and to each other).
        void PerpendicularBasis(const float dir[3], float a[3], float b[3])
        {
            const float up[3] = { 0.0f, 1.0f, 0.0f };
            const float side[3] = { 1.0f, 0.0f, 0.0f };
            Math::Cross(std::fabs(dir[1]) > 0.99f ? side : up, dir, a);
            const float length = std::sqrt(Math::Dot3(a, a));
            for (int i = 0; i < 3; ++i)
            {
                a[i] /= length;
            }
            Math::Cross(dir, a, b);
        }

        // Circle of `radius` around `centre` in the plane spanned by unit vectors a and b.
        void DrawCircle3D(const IconCanvas& canvas, const float centre[3], const float a[3], const float b[3], float radius,
                          ImU32 color, float thickness)
        {
            float previous[3] = {};
            for (int i = 0; i <= CIRCLE_SEGMENTS; ++i)
            {
                const float angle = TWO_PI * static_cast<float>(i) / static_cast<float>(CIRCLE_SEGMENTS);
                const float c = std::cos(angle) * radius;
                const float s = std::sin(angle) * radius;
                float point[3];
                for (int k = 0; k < 3; ++k)
                {
                    point[k] = centre[k] + a[k] * c + b[k] * s;
                }
                if (i > 0)
                {
                    canvas.Line(previous, point, color, thickness);
                }
                std::copy(point, point + 3, previous);
            }
        }

        void DrawLabel(const IconCanvas& canvas, const ImVec2& at, float radius, ImU32 color, const char* text)
        {
            canvas.drawList->AddText(ImVec2(at.x + radius + 3.0f, at.y - 7.0f), color, text);
        }

        bool DrawPointLight(const IconCanvas& canvas, const PointLight& light, size_t index, bool selected)
        {
            const Vector3& p = light.Transform().position;
            const float position[3] = { p.x, p.y, p.z };
            ImVec2 screen;
            if (!canvas.Project(position, screen))
            {
                return false;
            }
            const ImU32 color = LightColor(light.ColorData(), 230);
            const ImU32 outline = selected ? SELECTED_COLOR : color;
            canvas.drawList->AddCircleFilled(screen, ICON_RADIUS, LightColor(light.ColorData(), 90), 20);
            canvas.drawList->AddCircle(screen, ICON_RADIUS, outline, 20, 2.0f);
            canvas.drawList->AddLine(ImVec2(screen.x - ICON_RADIUS * 0.6f, screen.y), ImVec2(screen.x + ICON_RADIUS * 0.6f, screen.y),
                                     outline, 1.5f);
            canvas.drawList->AddLine(ImVec2(screen.x, screen.y - ICON_RADIUS * 0.6f), ImVec2(screen.x, screen.y + ICON_RADIUS * 0.6f),
                                     outline, 1.5f);
            char label[16];
            std::snprintf(label, sizeof(label), "P%zu", index);
            DrawLabel(canvas, screen, ICON_RADIUS, outline, label);
            if (selected)
            {
                // Range sphere as three great circles.
                const float axes[3][3] = { { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f } };
                DrawCircle3D(canvas, position, axes[0], axes[1], light.Range(), color, 1.5f);
                DrawCircle3D(canvas, position, axes[1], axes[2], light.Range(), color, 1.5f);
                DrawCircle3D(canvas, position, axes[0], axes[2], light.Range(), color, 1.5f);
            }
            return true;
        }

        bool DrawSpotLight(const IconCanvas& canvas, const SpotLight& light, size_t index, bool selected)
        {
            const Vector3& p = light.Transform().position;
            const float position[3] = { p.x, p.y, p.z };
            ImVec2 screen;
            if (!canvas.Project(position, screen))
            {
                return false;
            }
            const ImU32 color = LightColor(light.ColorData(), 230);
            const ImU32 outline = selected ? SELECTED_COLOR : color;
            const ImVec2 top(screen.x, screen.y - ICON_RADIUS);
            const ImVec2 right(screen.x + ICON_RADIUS, screen.y);
            const ImVec2 bottom(screen.x, screen.y + ICON_RADIUS);
            const ImVec2 left(screen.x - ICON_RADIUS, screen.y);
            canvas.drawList->AddQuadFilled(top, right, bottom, left, LightColor(light.ColorData(), 90));
            canvas.drawList->AddQuad(top, right, bottom, left, outline, 2.0f);
            char label[16];
            std::snprintf(label, sizeof(label), "S%zu", index);
            DrawLabel(canvas, screen, ICON_RADIUS, outline, label);

            float dir[3];
            Math::DirectionFromYawPitch(light.Transform().rotation.yaw, light.Transform().rotation.pitch, dir);
            float tip[3];
            for (int i = 0; i < 3; ++i)
            {
                tip[i] = position[i] + dir[i] * SPOT_ARROW_LENGTH;
            }
            canvas.Line(position, tip, outline, 2.0f);
            if (!selected)
            {
                return true;
            }
            float a[3];
            float b[3];
            PerpendicularBasis(dir, a, b);
            const float range = light.Range();
            const float angles[2] = { light.OuterAngle(), light.InnerAngle() };
            const ImU32 colors[2] = { color, LightColor(light.ColorData(), 115) };
            for (int c = 0; c < 2; ++c)
            {
                const float along = range * std::cos(angles[c]);
                const float radius = range * std::sin(angles[c]);
                float centre[3];
                for (int i = 0; i < 3; ++i)
                {
                    centre[i] = position[i] + dir[i] * along;
                }
                DrawCircle3D(canvas, centre, a, b, radius, colors[c], 1.5f);
                if (c > 0)
                {
                    continue;
                }
                // Four spokes from the apex to the outer circle.
                for (int spoke = 0; spoke < 4; ++spoke)
                {
                    const float angle = TWO_PI * 0.25f * static_cast<float>(spoke);
                    float rim[3];
                    for (int i = 0; i < 3; ++i)
                    {
                        rim[i] = centre[i] + (a[i] * std::cos(angle) + b[i] * std::sin(angle)) * radius;
                    }
                    canvas.Line(position, rim, colors[c], 1.5f);
                }
            }
            return true;
        }

        // Frustum wireframe to FRUSTUM_DEPTH with an "up" triangle above the far rectangle (UE's camera actor).
        bool DrawCamera(const IconCanvas& canvas, const Camera& camera, const char* label, ImU32 color)
        {
            const Renderer::RenderCameraProxy cam = camera.BuildRenderCameraProxy(canvas.size.x, canvas.size.y);
            const float* apex = cam.cameraPosition;
            ImVec2 screen;
            if (!canvas.Project(apex, screen))
            {
                return false;
            }
            float tanHalfFovX = 0.0f;
            float tanHalfFovY = 0.0f;
            Common::Math::PerspectiveTanHalfFov(cam.projection, tanHalfFovX, tanHalfFovY);
            const float halfHeight = tanHalfFovY * FRUSTUM_DEPTH;
            const float halfWidth = tanHalfFovX * FRUSTUM_DEPTH;
            const float signs[4][2] = { { -1.0f, -1.0f }, { 1.0f, -1.0f }, { 1.0f, 1.0f }, { -1.0f, 1.0f } };
            float corners[4][3];
            for (int c = 0; c < 4; ++c)
            {
                for (int i = 0; i < 3; ++i)
                {
                    corners[c][i] = apex[i] + cam.cameraForward[i] * FRUSTUM_DEPTH + cam.cameraRight[i] * halfWidth * signs[c][0]
                                    + cam.cameraUp[i] * halfHeight * signs[c][1];
                }
            }
            for (int c = 0; c < 4; ++c)
            {
                canvas.Line(apex, corners[c], color, 1.5f);
                canvas.Line(corners[c], corners[(c + 1) % 4], color, 1.5f);
            }
            float upTip[3];
            float upLeft[3];
            float upRight[3];
            for (int i = 0; i < 3; ++i)
            {
                const float topCentre = apex[i] + cam.cameraForward[i] * FRUSTUM_DEPTH + cam.cameraUp[i] * halfHeight;
                upTip[i] = topCentre + cam.cameraUp[i] * halfHeight * 0.5f;
                upLeft[i] = topCentre - cam.cameraRight[i] * halfWidth * 0.4f;
                upRight[i] = topCentre + cam.cameraRight[i] * halfWidth * 0.4f;
            }
            canvas.Line(upLeft, upTip, color, 1.5f);
            canvas.Line(upTip, upRight, color, 1.5f);
            canvas.Line(upRight, upLeft, color, 1.5f);
            canvas.drawList->AddCircleFilled(screen, CAMERA_DOT_RADIUS, color, 16);
            DrawLabel(canvas, screen, CAMERA_DOT_RADIUS, color, label);
            return true;
        }

        // Wind source / smoke emitter: a square marker; when selected, its radius as three great circles.
        bool DrawSourceMarker(const IconCanvas& canvas, const float position[3], float radius, const char* label, ImU32 color,
                              bool selected)
        {
            ImVec2 screen;
            if (!canvas.Project(position, screen))
            {
                return false;
            }
            const ImU32 outline = selected ? SELECTED_COLOR : color;
            const float half = ICON_RADIUS * 0.7f;
            canvas.drawList->AddRect(ImVec2(screen.x - half, screen.y - half), ImVec2(screen.x + half, screen.y + half), outline,
                                     0.0f, 0, 2.0f);
            DrawLabel(canvas, screen, ICON_RADIUS, outline, label);
            if (selected)
            {
                const float axes[3][3] = { { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f } };
                DrawCircle3D(canvas, position, axes[0], axes[1], radius, color, 1.5f);
                DrawCircle3D(canvas, position, axes[1], axes[2], radius, color, 1.5f);
                DrawCircle3D(canvas, position, axes[0], axes[2], radius, color, 1.5f);
            }
            return true;
        }
    }

    void EditorViewportIcons::Draw(ApplicationCore& app, const EditorSelection& selection)
    {
        m_lastIconCount = 0;
        const EngineViewport view = app.GetActiveView();
        if (!m_visible || !view.IsValid())
        {
            return;
        }
        IconCanvas canvas;
        canvas.proxy = view.BuildProxy();
        canvas.origin = ImVec2(view.x, view.y);
        canvas.size = ImVec2(view.width, view.height);
        canvas.drawList = ImGui::GetBackgroundDrawList();
        canvas.drawList->PushClipRect(canvas.origin, ImVec2(view.x + view.width, view.y + view.height), true);

        const std::vector<PointLight*> pointLights = app.GetPointLightObjects();
        // Hidden lights (SObject::IsVisible) get no icon, like hidden models get no pick; WorldObjects still lists them.
        for (size_t i = 0; i < pointLights.size(); ++i)
        {
            if (!pointLights[i]->IsVisible())
            {
                continue;
            }
            m_lastIconCount += DrawPointLight(canvas, *pointLights[i], i, selection.object == pointLights[i]) ? 1u : 0u;
        }
        const std::vector<SpotLight*> spotLights = app.GetSpotLightObjects();
        for (size_t i = 0; i < spotLights.size(); ++i)
        {
            if (!spotLights[i]->IsVisible())
            {
                continue;
            }
            m_lastIconCount += DrawSpotLight(canvas, *spotLights[i], i, selection.object == spotLights[i]) ? 1u : 0u;
        }
        const std::vector<Camera*> cameras = app.GetCameraObjects();
        for (size_t i = 0; i < cameras.size(); ++i)
        {
            const Camera* camera = cameras[i];
            if (camera == view.camera)
            {
                continue;
            }
            const bool isMain = camera == app.GetMainCamera();
            char label[16];
            if (isMain)
            {
                std::snprintf(label, sizeof(label), "Main");
            }
            else
            {
                std::snprintf(label, sizeof(label), "Cam%zu", i);
            }
            const ImU32 color = selection.object == camera ? SELECTED_COLOR : (isMain ? MAIN_CAMERA_COLOR : CAMERA_COLOR);
            m_lastIconCount += DrawCamera(canvas, *camera, label, color) ? 1u : 0u;
        }
        for (const Renderer::Simulation::DynamicWindSource& source : app.GetDynamicWind().Sources())
        {
            char label[16];
            std::snprintf(label, sizeof(label), "W%u", source.id);
            const bool selected = selection.kind == EditorObjectKind::WindSource && selection.index == source.id;
            m_lastIconCount += DrawSourceMarker(canvas, source.position, source.radius, label, WIND_COLOR, selected) ? 1u : 0u;
        }
        if (app.GetSmokeEnabled())
        {
            float position[3];
            float radius = 0.0f;
            app.GetSmokeEmitter(position, radius);
            const bool selected = selection.kind == EditorObjectKind::SmokeSource;
            m_lastIconCount += DrawSourceMarker(canvas, position, radius, "Smoke", SMOKE_COLOR, selected) ? 1u : 0u;
        }
        canvas.drawList->PopClipRect();
    }
}
