#pragma once

#include <cstdint>

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
}

namespace SasamiEngine::inline Application::Editor
{
    struct EditorSelection;

    // ED-1: draws an icon for every point light, spot light and camera in the active view, like UE's
    // editor sprites, so objects without geometry can be seen and clicked (EditorPicking uses the
    // same positions). The selected light also shows its range (point: three great circles, spot:
    // the outer/inner cone); a camera shows a small view frustum. The camera rendering the view is
    // skipped. ImGui background draw list, no depth test, hidden with the rest of ImGui.
    class EditorViewportIcons
    {
    public:
        void Draw(ApplicationCore& app, const EditorSelection& selection);

        void SetVisible(bool visible) { m_visible = visible; }
        bool IsVisible() const { return m_visible; }
        // Icons drawn by the last Draw (for `editor icons`).
        uint32_t LastIconCount() const { return m_lastIconCount; }

    private:
        bool m_visible = true;
        uint32_t m_lastIconCount = 0;
    };
}

namespace SasamiEngine::inline Application { using namespace Editor; }
