#pragma once

namespace SasamiEngine::inline Application::Editor
{
    class EditorWindows;

    // Owns the "[SasamiEditor][State]" entry of imgui.ini. It used to remember whether the editor
    // was shown; since 2026-11-07 every app starts with the editor shown, like a game engine opening
    // in its editor, so the old "Visible=" line is read and dropped. It keeps "ShowStats=" (ED-2,
    // EditorStatsOverlay), shared by every app since imgui.ini is shared.
    // Register right after the ImGui context exists and before the first NewFrame.
    class EditorStartupSettings
    {
    public:
        static void Register(EditorWindows& editor);
        // Ask ImGui to write imgui.ini again after a saved setting changed.
        static void MarkDirty();
    };
}

namespace SasamiEngine::inline Application { using namespace Editor; }
