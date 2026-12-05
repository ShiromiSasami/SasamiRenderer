#include "CameraPathKeyEditor.h"
#include "Application/Tools/AppTools.h"
#include "Application/Viewport/EngineViewport.h"

#include "Application/ApplicationCore.h"
#include "Application/Debug/WindOverlayProjection.h"
#include "Application/Editor/EditorGizmo.h"
#include "Application/Editor/EditorSelection.h"
#include "Application/Editor/EditorWindows.h"
#include "Application/Object/Camera.h"
#include "Application/RenderTypes/Graphics.h"

#include "imgui.h"
#include "ImGuizmo/ImGuizmo.h"

namespace SasamiEngine::Sample::Cinema
{
    namespace
    {
        constexpr float PICK_RADIUS_PX = 10.0f;
        constexpr float CLICK_DRAG_LIMIT_SQ = 4.0f * 4.0f;   // same as EditorWindows
    }

    const char* CameraPathKeyOperationName(CameraPathKeyEditor::Operation operation)
    {
        return operation == CameraPathKeyEditor::Operation::Rotate ? "rotate" : "translate";
    }

    int PickCameraKey(const Application::Graphics::RenderCameraProxy& proxy, float width, float height, const CameraSpline& spline,
                      float x, float y, float radiusPx)
    {
        int best = -1;
        float bestSq = radiusPx * radiusPx;
        const auto& keys = spline.Keys();
        for (size_t i = 0; i < keys.size(); ++i)
        {
            ImVec2 screen;
            if (!Debug::ProjectToOverlay(proxy, ImVec2(0.0f, 0.0f), ImVec2(width, height), keys[i].position, screen))
            {
                continue;
            }
            const float dx = screen.x - x;
            const float dy = screen.y - y;
            const float sq = dx * dx + dy * dy;
            if (sq <= bestSq)
            {
                bestSq = sq;
                best = int(i);
            }
        }
        return best;
    }

    void CameraPathKeyEditor::Validate(const CameraSpline& spline)
    {
        if (m_selected >= int(spline.Keys().size()))
        {
            m_selected = -1;
        }
    }

    void CameraPathKeyEditor::Draw(Application::ApplicationCore& app, CameraSpline& spline)
    {
        Validate(spline);
        const Application::EngineViewport view = app.GetActiveView();
        Application::Camera* camera = view.camera;
        const ImVec2 viewPos(view.x, view.y);
        const ImVec2 viewSize(view.width, view.height);
        if (app.GetEditorMode() != Application::EditorMode::Edit || !camera || viewSize.x <= 0.0f ||
            viewSize.y <= 0.0f)
        {
            m_pressOnGizmo = false;
            return;
        }
        const ImGuiIO& io = ImGui::GetIO();
        const Application::Graphics::RenderCameraProxy proxy = camera->BuildRenderCameraProxy(viewSize.x, viewSize.y);
        const bool clicked = ImGui::IsMouseClicked(ImGuiMouseButton_Left);

        if (m_selected >= 0)
        {
            float view[16];
            Application::BuildEditorViewMatrix(proxy, view);
            float projection[16];
            Application::BuildEditorGizmoProjection(proxy, projection);
            CameraKey key = spline.Keys()[size_t(m_selected)];
            float matrix[16];
            Application::GizmoMatrixFromYawPitch(key.position, key.yaw, key.pitch, matrix);

            ImGuizmo::SetOrthographic(false);
            ImGuizmo::SetDrawlist(ImGui::GetBackgroundDrawList());
            ImGuizmo::SetRect(viewPos.x, viewPos.y, viewSize.x, viewSize.y);
            ImGuizmo::Enable(!io.WantCaptureMouse || ImGuizmo::IsUsingAny());
            ImGuizmo::PushID("CinemaPathKey");
            const ImGuizmo::OPERATION op = m_operation == Operation::Rotate ? ImGuizmo::ROTATE : ImGuizmo::TRANSLATE;
            if (ImGuizmo::Manipulate(view, projection, op, ImGuizmo::LOCAL, matrix))
            {
                key.position[0] = matrix[12];
                key.position[1] = matrix[13];
                key.position[2] = matrix[14];
                if (m_operation == Operation::Rotate)
                {
                    Application::YawPitchFromGizmoMatrix(matrix, key.yaw, key.pitch);
                }
                spline.SetKey(size_t(m_selected), key);
                ++m_editCount;
            }
            if (clicked)
            {
                m_pressOnGizmo = ImGuizmo::IsUsing();
            }
            ImGuizmo::PopID();
        }
        else if (clicked)
        {
            m_pressOnGizmo = false;
        }

        if (io.WantCaptureMouse || !ImGui::IsMouseReleased(ImGuiMouseButton_Left) ||
            io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] >= CLICK_DRAG_LIMIT_SQ)
        {
            return;
        }
        Application::EditorSelection& editorSelection = Tools::GetEditorWindows(app).Selection();
        if (m_pressOnGizmo)
        {
            // The editor picked whatever lay under the gizmo handle on this release; the click was ours.
            editorSelection.Clear();
            return;
        }
        const int picked = PickCameraKey(proxy, viewSize.x, viewSize.y, spline,
                                         io.MousePos.x - viewPos.x, io.MousePos.y - viewPos.y, PICK_RADIUS_PX);
        m_selected = picked;
        if (picked >= 0)
        {
            editorSelection.Clear();
        }
    }
}
