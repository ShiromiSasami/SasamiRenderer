#pragma once

#include "Application/EditorMode.h"

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
}

namespace SasamiEngine::inline Application::Editor
{
    // Stage E1: derives the EditorMode once per frame from the editor's visibility and its Play session,
    // and reports transitions to the app. Cameras are not touched here: since view framework V1 the
    // ViewportManager shows the Scene view's own editor camera in Edit and the untouched game camera in
    // Game / Play, so every Play starts from where the game camera was (EditorPlaySession restores it
    // on Stop). Hiding the editor while playing stops the play, like closing a PIE window.
    class EditorModeController
    {
    public:
        // Returns true when the mode changed this call; from/to are reported through the app hook.
        bool Tick(ApplicationCore& app);
        EditorMode Mode() const { return m_mode; }

    private:
        EditorMode m_mode = EditorMode::Game;
    };
}

namespace SasamiEngine::inline Application { using namespace Editor; }
