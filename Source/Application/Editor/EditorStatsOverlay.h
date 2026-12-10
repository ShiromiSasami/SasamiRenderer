#pragma once

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
}

namespace SasamiEngine::inline Application::Editor
{
    // ED-2: FPS / frame ms / GPU ms in the top-right corner of the active view, replacing each app's own
    // FPS line. FPS / ms are ImGui's averaged io.Framerate (most apps showed that already), GPU ms is the sum of the render-graph pass timings (the same total as `render.gputime`,
    // a few frames old); "--" when the backend has no timestamps. Toggled by View > Show FPS and
    // `editor stats on|off`, remembered in imgui.ini (EditorStartupSettings). Drawn on the ImGui
    // background list, so app.ui hide hides it with the rest of ImGui.
    class EditorStatsOverlay
    {
    public:
        void Draw(ApplicationCore& app);

        void SetVisible(bool visible);
        bool IsVisible() const { return m_visible; }

    private:
        bool m_visible = true;
    };
}

namespace SasamiEngine::inline Application { using namespace Editor; }
