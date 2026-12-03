#pragma once

#include "CameraSpline.h"

#include <cstddef>

namespace SasamiEngine::Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
}

namespace SasamiEngine::Common::Graphics { struct RenderCameraProxy; }

namespace SasamiEngine::Sample::Cinema
{
    // Index of the key whose projected position lies nearest to (x, y) (display pixels relative to the viewport
    // origin) within radiusPx, or -1. Keys behind the camera never match.
    int PickCameraKey(const Common::Graphics::RenderCameraProxy& proxy, float width, float height, const CameraSpline& spline,
                      float x, float y, float radiusPx);

    // Stage E2-2b: selects one camera-path key with a left click on its marker (Edit mode, not over ImGui, drag
    // < 4 px, like the editor's picking) and edits it with an ImGuizmo gizmo (translate, or rotate yaw/pitch; roll
    // is dropped because keys have none). Picking a key clears the editor's own selection, which has just picked
    // whatever lay under the cursor, so only one gizmo shows. A click elsewhere deselects the key.
    class CameraPathKeyEditor
    {
    public:
        enum class Operation
        {
            Translate,
            Rotate,
        };

        // Call once per frame from an ImGui overlay after the editor windows (their ImGuizmo::BeginFrame).
        void Draw(Application::ApplicationCore& app, CameraSpline& spline);

        int Selected() const { return m_selected; }
        void Select(int index) { m_selected = index; }
        // Drops the selection when the key no longer exists (removed, cleared, loaded).
        void Validate(const CameraSpline& spline);
        Operation GetOperation() const { return m_operation; }
        void SetOperation(Operation operation) { m_operation = operation; }
        unsigned EditCount() const { return m_editCount; }

    private:
        int m_selected = -1;
        Operation m_operation = Operation::Translate;
        bool m_pressOnGizmo = false;
        unsigned m_editCount = 0;
    };

    const char* CameraPathKeyOperationName(CameraPathKeyEditor::Operation operation);
}
