#pragma once

namespace SasamiEngine::inline Application
{
    // Which world the user is looking at (stage E1, after UE's editor / PIE split).
    //   Game: the editor is hidden; the app runs exactly as without an editor (the default).
    //   Edit: the editor is shown and not playing; the Scene view (editor camera) is shown and the app is
    //         expected to hold its game time (apps decide, see IApplication::OnEditorModeChanged).
    //   Play: the editor's Play is running; the Game view (app camera) is shown and the app plays from its start.
    // Framework side (ApplicationCore, IApplication and ViewportManager keep the mode); the tools derive it
    // (Editor::EditorModeController) and report it through ApplicationCore::NotifyEditorModeChanged.
    enum class EditorMode
    {
        Game,
        Edit,
        Play,
    };

    inline const char* EditorModeName(EditorMode mode)
    {
        switch (mode)
        {
        case EditorMode::Edit:
            return "edit";
        case EditorMode::Play:
            return "play";
        default:
            return "game";
        }
    }
}
