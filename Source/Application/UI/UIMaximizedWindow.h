#pragma once

namespace SasamiEngine::inline Application::UI
{
    class MaximizeState;

    // Begins the window that shows a maximized panel's contents over the whole work area (below the
    // main menu bar), with a "Restore" button on top. Not docked, not saved to imgui.ini; every
    // panel shares one window id, so the panel's own docked window keeps its place. Always call
    // ImGui::End() afterwards, like ImGui::Begin. Returns false when there is nothing to draw.
    bool BeginMaximizedWindow(const char* title, MaximizeState& state);
}
