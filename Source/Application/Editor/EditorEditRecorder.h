#pragma once

#include "Application/Editor/EditorSceneSnapshot.h"
#include "Application/Editor/EditorSelection.h"

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
}

namespace SasamiEngine::inline Application::Editor
{
    class EditorUndoHistory;

    // Turns editor interactions into undo entries. Call Tick once per editor frame after the gizmo and
    // the Details panel have run. While nothing is being edited it keeps the selected object's current
    // state; when an edit (gizmo drag, Details widget held) ends, that state and the new one become one
    // EditorUndoHistory entry. Taking "before" on the idle frames, not on the first edit frame, keeps a
    // gizmo's first-frame delta inside the entry. Edits made without an interaction (debug commands,
    // app code) are not recorded.
    class EditorEditRecorder
    {
    public:
        void Tick(ApplicationCore& app, const EditorSelection& selection, bool interacting, EditorUndoHistory& history);
        // Forget the idle state (after undo / redo or Play, so they are not recorded as edits).
        void Reset() { m_idle.Clear(); m_wasInteracting = false; }

    private:
        EditorSceneSnapshot m_idle;
        EditorObjectKind m_idleKind = EditorObjectKind::None;
        const void* m_idleObject = nullptr;
        uint32_t m_idleIndex = 0;  // WindSource id
        bool m_wasInteracting = false;
    };
}

namespace SasamiEngine::inline Application { using namespace Editor; }
