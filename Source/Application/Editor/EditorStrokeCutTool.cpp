#include "Application/Editor/EditorStrokeCutTool.h"

#include "Application/ApplicationCore.h"
#include "Application/Editor/EditorWindows.h"
#include "Application/Viewport/EngineViewport.h"

#include "imgui.h"

#include <algorithm>
#include <cmath>

namespace SasamiEngine::inline Application::Editor
{
    void EditorStrokeCutTool::Arm(const StaticModelSliceOptions& options, Closing closing)
    {
        m_armed = true;
        m_drawing = false;
        m_options = options;
        m_closing = closing;
        m_pixels.clear();
        m_lastResult = "draw the cut in the view (Esc cancels)";
    }

    void EditorStrokeCutTool::Disarm()
    {
        m_armed = false;
        m_drawing = false;
        m_pixels.clear();
    }

    bool EditorStrokeCutTool::IsClosedStroke(const std::vector<float>& pixels, Closing closing)
    {
        if (closing != Closing::Auto)
        {
            return closing == Closing::Closed;
        }
        if (pixels.size() < 6)
        {
            return false;
        }
        const float dx = pixels[pixels.size() - 2] - pixels[0];
        const float dy = pixels.back() - pixels[1];
        return dx * dx + dy * dy <= CLOSE_PIXELS * CLOSE_PIXELS;
    }

    bool EditorStrokeCutTool::Update(ApplicationCore& app, EditorWindows& editor)
    {
        if (!m_armed)
        {
            return false;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        {
            Disarm();
            m_lastResult = "cancelled";
            return false;
        }
        const EngineViewport view = app.GetActiveView();
        if (!view.IsValid())
        {
            return true;
        }
        const ImGuiIO& io = ImGui::GetIO();
        float x = 0.0f;
        float y = 0.0f;
        view.ToViewPixels(io.MousePos.x, io.MousePos.y, x, y);
        const bool inView = x >= 0.0f && y >= 0.0f && x < view.width && y < view.height;
        if (!m_drawing && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.WantCaptureMouse && inView)
        {
            m_drawing = true;
            m_pixels = { x, y };
        }

        ImDrawList* drawList = ImGui::GetBackgroundDrawList();
        drawList->PushClipRect(ImVec2(view.x, view.y), ImVec2(view.x + view.width, view.y + view.height), true);
        if (!m_drawing)
        {
            drawList->AddText(ImVec2(view.x + 12.0f, view.y + 36.0f), IM_COL32(255, 220, 120, 255),
                              "Cut: drag a stroke over the model (end near the start = cut out). Esc cancels.");
            drawList->PopClipRect();
            return true;
        }

        if (ImGui::IsMouseDown(ImGuiMouseButton_Left))
        {
            const float cx = (std::clamp)(x, 0.0f, view.width - 1.0f);
            const float cy = (std::clamp)(y, 0.0f, view.height - 1.0f);
            const float dx = cx - m_pixels[m_pixels.size() - 2];
            const float dy = cy - m_pixels.back();
            if (dx * dx + dy * dy >= MIN_STEP_PIXELS * MIN_STEP_PIXELS)
            {
                m_pixels.push_back(cx);
                m_pixels.push_back(cy);
            }
        }
        const bool closed = IsClosedStroke(m_pixels, m_closing);
        const ImU32 colour = closed ? IM_COL32(120, 255, 160, 255) : IM_COL32(255, 200, 60, 255);
        for (size_t i = 2; i + 1 < m_pixels.size(); i += 2)
        {
            drawList->AddLine(ImVec2(view.x + m_pixels[i - 2], view.y + m_pixels[i - 1]),
                              ImVec2(view.x + m_pixels[i], view.y + m_pixels[i + 1]), colour, 2.0f);
        }
        if (closed && m_pixels.size() >= 4)
        {
            drawList->AddLine(ImVec2(view.x + m_pixels[m_pixels.size() - 2], view.y + m_pixels.back()),
                              ImVec2(view.x + m_pixels[0], view.y + m_pixels[1]), colour, 1.0f);
        }
        drawList->PopClipRect();

        if (ImGui::IsMouseReleased(ImGuiMouseButton_Left))
        {
            m_drawing = false;
            m_armed = false;
            StaticModelStrokeCut stroke;
            if (m_pixels.size() < 4 || !BuildStrokeCutFromViewPixels(view.BuildProxy(), view.width, view.height, m_pixels, closed, stroke))
            {
                m_lastResult = "ERR the stroke is too short";
            }
            else
            {
                StaticModelSliceReport report;
                m_lastResult = editor.CutModelByStroke(app, nullptr, stroke, m_options, report);
            }
            m_pixels.clear();
        }
        return true;
    }
}
