#pragma once

#include "Application/Object/StaticModelSlicer.h"

#include <string>
#include <vector>

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
}

namespace SasamiEngine::inline Application::Editor
{
    class EditorWindows;

    // Details "Draw cut" / `mesh.cut draw`: while armed, a left drag in the 3D view draws a stroke over it
    // (ImGui background draw list, like the other editor overlays). On release the selected static model is cut along the stroke extruded away
    // from the view camera (EditorWindows::CutModelByStroke). The stroke is closed (a cookie cutter) when its
    // end comes back within CLOSE_PIXELS of its start, else open (splits the model in two along it), unless
    // `closing` forces one. Esc or Disarm cancels; the tool disarms after one cut.
    class EditorStrokeCutTool
    {
    public:
        enum class Closing
        {
            Auto,
            Closed,
            Open,
        };

        static constexpr float CLOSE_PIXELS = 20.0f;
        static constexpr float MIN_STEP_PIXELS = 3.0f;

        void Arm(const StaticModelSliceOptions& options, Closing closing);
        void Disarm();
        bool IsArmed() const { return m_armed; }

        // Called by EditorWindows::Draw while editing. True while armed: the tool owns left clicks in the
        // view, so picking and the gizmo stay off.
        bool Update(ApplicationCore& app, EditorWindows& editor);

        // Whether a stroke of view pixels counts as closed under `closing`.
        static bool IsClosedStroke(const std::vector<float>& pixels, Closing closing);

        const std::string& LastResult() const { return m_lastResult; }

    private:
        bool m_armed = false;
        bool m_drawing = false;
        Closing m_closing = Closing::Auto;
        StaticModelSliceOptions m_options;
        std::vector<float> m_pixels;  // view pixels, x0, y0, ...
        std::string m_lastResult;
    };
}

namespace SasamiEngine::inline Application { using namespace Editor; }
