#pragma once

namespace SasamiEngine::Application::Editor
{
    class EditorWindows;

    // Owns the "[SasamiEditor][State]" entry of imgui.ini. It used to remember whether the editor
    // was shown; since 2026-11-07 every app starts with the editor shown, like a game engine opening
    // in its editor, so the handler only reads the old entry and drops it (writes nothing).
    // Register right after the ImGui context exists and before the first NewFrame.
    class EditorStartupSettings
    {
    public:
        static void Register(EditorWindows& editor);
        // Ask ImGui to write imgui.ini again after the visible state changed.
        static void MarkDirty();
    };
}

namespace SasamiEngine::Application { using namespace Editor; }
