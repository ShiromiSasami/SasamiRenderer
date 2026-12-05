#include "WindSourceOverlay.h"
#include "Application/Input/WindTapGesture.h"
#include "ApplicationCore.h"
#include "Application/Debug/WindOverlayProjection.h"
#include "Object/Camera.h"
#include "Application/RenderTypes/Graphics.h"
#include "imgui.h"

#include <algorithm>
#include <cmath>
#include "Application/RenderTypes/Simulation.h"

namespace SasamiEngine::Sample::Fluid
{
    namespace
    {
        constexpr float ARROW_SECONDS = 0.25f; // arrow length = velocity * this
        constexpr float MIN_ARROW_METRES = 0.3f;

        void DrawArrow(ImDrawList* drawList, const ImVec2& a, const ImVec2& b, ImU32 color, float thickness)
        {
            drawList->AddLine(a, b, color, thickness);
            const float dx = b.x - a.x;
            const float dy = b.y - a.y;
            const float len = std::sqrt(dx * dx + dy * dy);
            if (len < 1.0f) {
                return;
            }
            const float ux = dx / len;
            const float uy = dy / len;
            const float head = (std::min)(12.0f, len * 0.4f);
            drawList->AddLine(b, ImVec2(b.x - head * (ux - 0.5f * uy), b.y - head * (uy + 0.5f * ux)), color, thickness);
            drawList->AddLine(b, ImVec2(b.x - head * (ux + 0.5f * uy), b.y - head * (uy - 0.5f * ux)), color, thickness);
        }
    }

    void WindSourceOverlay::Draw(ApplicationCore& app, const Application::Simulation::DynamicWindSources& winds, const Application::Input::WindTapGesture& gesture) const
    {
        const EngineViewport view = app.GetActiveView();
        if (!view.IsValid() || (winds.Empty() && !gesture.IsDragging())) {
            return;
        }
        const Application::Graphics::RenderCameraProxy proxy = view.BuildProxy();
        const ImVec2 origin(view.x, view.y);
        const ImVec2 size(view.width, view.height);
        ImDrawList* drawList = ImGui::GetBackgroundDrawList();

        for (const Application::Simulation::DynamicWindSource& s : winds.Sources()) {
            ImVec2 centre;
            float depth = 0.0f;
            if (!Application::Debug::ProjectToOverlay(proxy, origin, size, s.position, centre, &depth)) {
                continue;
            }
            const float alpha = 0.25f + 0.75f * Application::Simulation::DynamicWindSources::Envelope(s);
            const ImU32 color = ImGui::GetColorU32(ImVec4(0.3f, 0.9f, 1.0f, alpha));
            const float radiusPx = s.radius * Application::Debug::OverlayPixelsPerUnit(proxy, size, depth);
            drawList->AddCircle(centre, (std::max)(radiusPx, 3.0f), color, 32, 1.5f);

            const float speed = std::sqrt(s.velocity[0] * s.velocity[0] + s.velocity[1] * s.velocity[1] + s.velocity[2] * s.velocity[2]);
            if (speed < 1e-4f) {
                continue;
            }
            const float length = (std::max)(speed * ARROW_SECONDS, MIN_ARROW_METRES) / speed;
            const float tip[3] = { s.position[0] + s.velocity[0] * length,
                                   s.position[1] + s.velocity[1] * length,
                                   s.position[2] + s.velocity[2] * length };
            ImVec2 tipPx;
            if (Application::Debug::ProjectToOverlay(proxy, origin, size, tip, tipPx)) {
                DrawArrow(drawList, centre, tipPx, color, 2.0f);
            }
        }

        if (gesture.IsDragging()) {
            ImVec2 a;
            ImVec2 b;
            if (Application::Debug::ProjectToOverlay(proxy, origin, size, gesture.PressPoint(), a) &&
                Application::Debug::ProjectToOverlay(proxy, origin, size, gesture.CurrentPoint(), b)) {
                DrawArrow(drawList, a, b, ImGui::GetColorU32(ImVec4(1.0f, 0.6f, 0.15f, 1.0f)), 2.5f);
            }
        }
    }
    void WindSourceOverlay::DrawTargetCurrent(ApplicationCore& app, const Application::Simulation::DynamicWindSources& winds, float secondsShown) const
    {
        constexpr int ARROWS_PER_AXIS = 12;
        const EngineViewport view = app.GetActiveView();
        const float scale = app.GetFluidCurrentSettings().enabled ? app.GetFluidCurrentScale() : 0.0f;
        if (!view.IsValid() || scale <= 0.0f) {
            return;
        }
        float ambient[3];
        app.GetSmokeWindVelocity(ambient);
        const float sizeX = app.GetFluidCellSize() * static_cast<float>(app.GetFluidCountX());
        const float sizeZ = app.GetFluidCellSize() * static_cast<float>(app.GetFluidCountZ());
        const float y = app.GetFluidSurfaceHeight();
        const Application::Graphics::RenderCameraProxy proxy = view.BuildProxy();
        const ImVec2 origin(view.x, view.y);
        const ImVec2 size(view.width, view.height);
        ImDrawList* drawList = ImGui::GetBackgroundDrawList();
        const ImU32 color = ImGui::GetColorU32(ImVec4(0.2f, 0.45f, 1.0f, 0.9f));
        for (int iz = 0; iz < ARROWS_PER_AXIS; ++iz) {
            for (int ix = 0; ix < ARROWS_PER_AXIS; ++ix) {
                const float p[3] = { app.GetFluidOriginX() + (ix + 0.5f) * sizeX / ARROWS_PER_AXIS, y,
                                     app.GetFluidOriginZ() + (iz + 0.5f) * sizeZ / ARROWS_PER_AXIS };
                float current[2];
                app.SampleFluidTargetCurrent(winds, ambient, scale, p, current);
                if (current[0] * current[0] + current[1] * current[1] < 1e-6f) {
                    continue;
                }
                const float tip[3] = { p[0] + current[0] * secondsShown, y, p[2] + current[1] * secondsShown };
                ImVec2 a;
                ImVec2 b;
                if (Application::Debug::ProjectToOverlay(proxy, origin, size, p, a) &&
                    Application::Debug::ProjectToOverlay(proxy, origin, size, tip, b)) {
                    DrawArrow(drawList, a, b, color, 1.5f);
                }
            }
        }
    }
}
