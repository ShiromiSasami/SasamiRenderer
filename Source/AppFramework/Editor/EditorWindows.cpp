#include "AppFramework/Editor/EditorWindows.h"
#include "AppFramework/Viewport/EngineViewport.h"

#include "AppFramework/ApplicationCore.h"
#include "AppFramework/Editor/EditorPicking.h"
#include "AppFramework/Editor/EditorStartupSettings.h"
#include "AppFramework/Object/Camera.h"
#include "AppFramework/UI/ImGuiCoordinator.h"
#include "AppFramework/UI/UIPanelRegistry.h"

#include "imgui.h"

namespace SasamiEngine::App
{
    namespace
    {
        // Squared pixels the mouse may move between press and release and still count as a click.
        constexpr float CLICK_DRAG_LIMIT_SQ = 16.0f;
    }

    void EditorWindows::SetVisible(bool visible)
    {
        if (m_visible != visible)
        {
            EditorStartupSettings::MarkDirty();
        }
        m_visible = visible;
        if (visible)
        {
            m_showHierarchy = true;
            m_showInspector = true;
            m_showContentBrowser = true;
        }
    }

    void EditorWindows::RequestLayoutReset()
    {
        m_showHierarchy = true;
        m_showInspector = true;
        m_showContentBrowser = true;
        m_dockLayout.RequestReset();
    }

    EditorObjectKind EditorWindows::PickAt(ApplicationCore& app, float x, float y)
    {
        const EngineViewport view = app.GetActiveView();
        Camera* camera = view.camera;
        const ImVec2 viewPos(view.x, view.y);
        const ImVec2 viewSize(view.width, view.height);
        if (camera == nullptr || viewSize.x <= 0.0f || viewSize.y <= 0.0f)
        {
            return EditorObjectKind::None;
        }
        const Render::RenderCameraProxy proxy = camera->BuildRenderCameraProxy(viewSize.x, viewSize.y);
        const EditorPickResult hit = PickEditorObject(app, proxy, x, y, viewSize.x, viewSize.y);
        if (hit.kind == EditorObjectKind::None)
        {
            m_selection.Clear();
        }
        else
        {
            m_selection.Select(hit.kind, hit.object, app.GetSceneGeneration());
        }
        return hit.kind;
    }

    std::string EditorWindows::AddObject(ApplicationCore& app, EditorObjectKind kind)
    {
        if (m_playSession.IsPlaying())
        {
            return "ERR stop playing first";
        }
        m_undoHistory.SetLifecycle(&m_sceneEditor);
        std::string error;
        SObject* object = m_sceneEditor.Add(app, kind, m_selection, m_undoHistory, error);
        if (object == nullptr)
        {
            return "ERR " + error;
        }
        m_editRecorder.Reset();
        return std::string("OK added=") + EditorObjectKindName(kind);
    }

    bool EditorWindows::CanDeleteSelection(const ApplicationCore& app) const
    {
        return !m_playSession.IsPlaying() && m_sceneEditor.CanDelete(app, m_selection.kind, m_selection.object, nullptr);
    }

    std::string EditorWindows::DeleteSelection(ApplicationCore& app)
    {
        if (m_playSession.IsPlaying())
        {
            return "ERR stop playing first";
        }
        m_undoHistory.SetLifecycle(&m_sceneEditor);
        const EditorObjectKind kind = m_selection.kind;
        std::string error;
        if (!m_sceneEditor.DeleteSelected(app, m_selection, m_undoHistory, error))
        {
            return "ERR " + error;
        }
        m_editRecorder.Reset();
        return std::string("OK deleted=") + EditorObjectKindName(kind);
    }

    bool EditorWindows::Undo(ApplicationCore& app)
    {
        if (m_playSession.IsPlaying() || !m_undoHistory.Undo(app))
        {
            return false;
        }
        m_editRecorder.Reset();
        return true;
    }

    bool EditorWindows::Redo(ApplicationCore& app)
    {
        if (m_playSession.IsPlaying() || !m_undoHistory.Redo(app))
        {
            return false;
        }
        m_editRecorder.Reset();
        return true;
    }

    void EditorWindows::Draw(ApplicationCore& app)
    {
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_E))
        {
            SetVisible(!IsVisible());
        }
        const bool editKeys = IsVisible() && !m_playSession.IsPlaying() && !ImGui::GetIO().WantTextInput;
        if (editKeys && ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Z))
        {
            Undo(app);
        }
        if (editKeys && (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Y)
                         || ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z)))
        {
            Redo(app);
        }

        if (m_sceneGeneration != app.GetSceneGeneration())
        {
            // Every object the history or the editor-owned list points at is gone.
            m_sceneGeneration = app.GetSceneGeneration();
            m_undoHistory.Clear();
            m_sceneEditor = EditorSceneEditor{};
            m_editRecorder.Reset();
        }
        m_undoHistory.SetLifecycle(&m_sceneEditor);
        if (editKeys && ImGui::IsKeyPressed(ImGuiKey_Delete, false) && !ImGui::GetIO().WantCaptureKeyboard
            && CanDeleteSelection(app))
        {
            DeleteSelection(app);
        }

        SceneHierarchyPanel::ValidateSelection(app, m_selection);
        const bool editing = IsVisible() && !m_playSession.IsPlaying();
        if (editing)
        {
            // Outline first, so the gizmo is drawn over it (both go to the background draw list).
            m_selectionOverlay.Draw(app, m_selection);
        }
        m_gizmo.Draw(app, m_selection, editing);

        if (editing)
        {
            const ImGuiIO& io = ImGui::GetIO();
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            {
                m_pressOnGizmo = m_gizmo.ConsumedClick();
            }
            if (!io.WantCaptureMouse && !m_pressOnGizmo && ImGui::IsMouseReleased(ImGuiMouseButton_Left)
                && io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] < CLICK_DRAG_LIMIT_SQ)
            {
                float x = 0.0f;
                float y = 0.0f;
                app.GetActiveView().ToViewPixels(io.MousePos.x, io.MousePos.y, x, y);
                PickAt(app, x, y);
                SceneHierarchyPanel::ValidateSelection(app, m_selection);
            }
        }
        if (!IsVisible())
        {
            return;
        }
        bool resetLayout = false;
        if (m_playSession.IsPlayingFullWindow())
        {
            // Full-window Play: no menu, panels or dock layout, only Stop over the game image.
            m_playToolbar.Draw(app, m_playSession, m_gizmo, 0);
            return;
        }
        m_mainMenu.Draw(app, ImGuiCoordinator::Instance().Panels(), m_showHierarchy, m_showInspector, m_showContentBrowser,
                        resetLayout);
        if (resetLayout)
        {
            RequestLayoutReset();
        }
        const ImGuiID dockSpaceId = ImGuiCoordinator::Instance().GetDockSpaceId();
        std::vector<std::string> appPanels;
        for (const UI::PanelInfo& panel : ImGuiCoordinator::Instance().Panels().List())
        {
            appPanels.push_back(panel.name);
        }
        m_dockLayout.Apply(dockSpaceId, appPanels);
        m_playToolbar.Draw(app, m_playSession, m_gizmo, dockSpaceId);
        const bool playing = m_playSession.IsPlaying();
        ImGui::BeginDisabled(playing);
        if (m_showHierarchy)
        {
            m_hierarchy.Draw(app, m_selection, &m_showHierarchy);
        }
        if (m_showInspector)
        {
            m_inspector.Draw(app, m_selection, &m_showInspector);
        }
        if (m_showContentBrowser)
        {
            m_contentBrowser.Draw(app, m_selection, &m_showContentBrowser);
        }
        ImGui::EndDisabled();
        if (playing)
        {
            m_editRecorder.Reset();
        }
        else
        {
            const bool interacting = m_gizmo.IsUsing() || (m_showInspector && m_inspector.IsEditing());
            m_editRecorder.Tick(app, m_selection, interacting, m_undoHistory);
        }
    }
}
