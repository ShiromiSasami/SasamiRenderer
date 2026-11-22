#pragma once

namespace SasamiEngine::App
{
    class EditorWindows;

    // Remembers whether the editor was shown, as a "[SasamiEditor][State]" entry in imgui.ini
    // (an ImGuiSettingsHandler, the way ImGui keeps window and dock state). Without an entry the
    // editor starts shown, like a game engine opening in its editor. Register right after the
    // ImGui context exists and before the first NewFrame, which is when imgui.ini is read.
    class EditorStartupSettings
    {
    public:
        static void Register(EditorWindows& editor);
        // Ask ImGui to write imgui.ini again after the visible state changed.
        static void MarkDirty();
    };
}
