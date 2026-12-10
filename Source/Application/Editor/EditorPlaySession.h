#pragma once

#include "Application/Editor/EditorSceneSnapshot.h"

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
}

namespace SasamiEngine::inline Application::Editor
{
    // Play / Stop of the editor (a minimal "play in editor"). Play captures the editable scene state
    // (EditorSceneSnapshot); while playing the editor panels are read-only and picking is off, and the
    // application keeps updating as usual. Stop writes the captured state back. There is no separate
    // game world: whatever the app changes outside the snapshot (particles, animation time, objects
    // created while playing) stays.
    class EditorPlaySession
    {
    public:
        // False when already playing.
        bool Play(const ApplicationCore& app);
        // False when not playing; `outReport` is filled on success.
        bool Stop(ApplicationCore& app, EditorSceneRestoreReport* outReport = nullptr);
        bool IsPlaying() const { return m_playing; }
        // V4: where Play shows the game. false (default) = in the editor's view area, panels stay;
        // true = the whole window like Game mode, with only a small Stop toolbar on top (UE "Play in
        // New Window" / full-screen PIE). A preference, kept across plays.
        void SetFullWindow(bool fullWindow) { m_fullWindow = fullWindow; }
        bool IsFullWindow() const { return m_fullWindow; }
        bool IsPlayingFullWindow() const { return m_playing && m_fullWindow; }

    private:
        EditorSceneSnapshot m_snapshot;
        bool m_playing = false;
        bool m_fullWindow = false;
    };
}

namespace SasamiEngine::inline Application { using namespace Editor; }
