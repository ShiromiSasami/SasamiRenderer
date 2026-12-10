#include "Application/Editor/EditorModeController.h"
#include "Application/Tools/AppTools.h"

#include "Application/ApplicationCore.h"
#include "Application/Editor/EditorWindows.h"

namespace SasamiEngine::inline Application::Editor
{
    bool EditorModeController::Tick(ApplicationCore& app)
    {
        EditorWindows& editor = Tools::GetEditorWindows(app);
        EditorPlaySession& session = editor.PlaySession();
        if (!editor.IsVisible() && session.IsPlaying())
        {
            // Hiding the editor ends the play, like closing a PIE window.
            session.Stop(app);
        }
        const EditorMode target = !editor.IsVisible() ? EditorMode::Game
                                : session.IsPlaying()  ? EditorMode::Play
                                                       : EditorMode::Edit;
        if (target == m_mode)
        {
            return false;
        }
        const EditorMode from = m_mode;
        m_mode = target;
        app.NotifyEditorModeChanged(from, target);
        return true;
    }
}
