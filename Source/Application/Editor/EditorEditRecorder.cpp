#include "Application/Editor/EditorEditRecorder.h"

#include "Application/Editor/EditorUndoHistory.h"

namespace SasamiEngine::inline Application::Editor
{
    void EditorEditRecorder::Tick(ApplicationCore& app, const EditorSelection& selection, bool interacting,
                                  EditorUndoHistory& history)
    {
        if (interacting)
        {
            m_wasInteracting = true;
            return;
        }
        if (m_wasInteracting && !m_idle.IsEmpty())
        {
            EditorSceneSnapshot after;
            after.CaptureObject(app, m_idleKind, m_idleObject, m_idleIndex);
            history.Record(m_idle, after);
        }
        m_wasInteracting = false;
        if (selection.IsEmpty())
        {
            m_idle.Clear();
            return;
        }
        m_idleKind = selection.kind;
        m_idleObject = selection.object;
        m_idleIndex = selection.index;
        m_idle.CaptureObject(app, m_idleKind, m_idleObject, m_idleIndex);
    }
}
