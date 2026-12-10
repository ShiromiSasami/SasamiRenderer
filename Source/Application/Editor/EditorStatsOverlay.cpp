#include "Application/Editor/EditorStatsOverlay.h"

#include "Application/ApplicationCore.h"
#include "Application/Editor/EditorStartupSettings.h"
#include "Application/Viewport/EngineViewport.h"

#include "imgui.h"

#include <cstdio>

namespace SasamiEngine::inline Application::Editor
{
    namespace
    {
        constexpr float MARGIN = 8.0f;
        constexpr float PADDING = 4.0f;
        constexpr ImU32 BACKGROUND_COLOR = IM_COL32(0, 0, 0, 140);
        constexpr ImU32 TEXT_COLOR = IM_COL32(230, 230, 230, 255);
    }

    void EditorStatsOverlay::SetVisible(bool visible)
    {
        if (m_visible != visible)
        {
            EditorStartupSettings::MarkDirty();
        }
        m_visible = visible;
    }

    void EditorStatsOverlay::Draw(ApplicationCore& app)
    {
        const EngineViewport view = app.GetActiveView();
        if (!m_visible || view.width <= 0.0f || view.height <= 0.0f)
        {
            return;
        }
        const float fps = ImGui::GetIO().Framerate;
        char gpuText[32] = "--";
        if (app.IsRendererReady())
        {
            double gpuMs = 0.0;
            const auto timings = app.GetGpuPassTimings();
            for (const auto& pass : timings)
            {
                gpuMs += pass.milliseconds;
            }
            if (!timings.empty())
            {
                std::snprintf(gpuText, sizeof(gpuText), "%.2f", gpuMs);
            }
        }
        char text[96];
        std::snprintf(text, sizeof(text), "%.1f FPS  %.2f ms  GPU %s ms", fps, fps > 0.0f ? 1000.0f / fps : 0.0f, gpuText);

        const ImVec2 size = ImGui::CalcTextSize(text);
        const ImVec2 textPos(view.x + view.width - MARGIN - PADDING - size.x, view.y + MARGIN + PADDING);
        ImDrawList* drawList = ImGui::GetBackgroundDrawList();
        drawList->AddRectFilled(ImVec2(textPos.x - PADDING, textPos.y - PADDING),
                                ImVec2(textPos.x + size.x + PADDING, textPos.y + size.y + PADDING), BACKGROUND_COLOR, 3.0f);
        drawList->AddText(textPos, TEXT_COLOR, text);
    }
}
