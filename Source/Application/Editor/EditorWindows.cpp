#include "Application/Editor/EditorWindows.h"
#include "Application/Viewport/EngineViewport.h"

#include "Application/ApplicationCore.h"
#include "Application/Editor/EditorPicking.h"
#include "Application/Editor/EditorStartupSettings.h"
#include "Application/Object/Camera.h"
#include "Application/Object/StaticModel.h"
#include "Application/UI/ImGuiCoordinator.h"
#include "Application/UI/UIPanelRegistry.h"
#include "Application/UI/UIMaximizedWindow.h"
#include "imgui_internal.h"

#include "imgui.h"

#include <algorithm>
#include <vector>

namespace SasamiEngine::inline Application::Editor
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
        const Renderer::RenderCameraProxy proxy = camera->BuildRenderCameraProxy(viewSize.x, viewSize.y);
        const EditorPickResult hit = PickEditorObject(app, proxy, x, y, viewSize.x, viewSize.y);
        if (hit.kind == EditorObjectKind::None)
        {
            m_selection.Clear();
        }
        else
        {
            m_selection.Select(hit.kind, hit.object, app.GetSceneGeneration(), hit.index);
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

    bool EditorWindows::CanDuplicateSelection(const ApplicationCore& app) const
    {
        return !m_playSession.IsPlaying() && m_sceneEditor.CanDuplicate(app, m_selection.kind, m_selection.object);
    }

    std::string EditorWindows::DuplicateSelection(ApplicationCore& app)
    {
        if (m_playSession.IsPlaying())
        {
            return "ERR stop playing first";
        }
        m_undoHistory.SetLifecycle(&m_sceneEditor);
        std::string error;
        if (m_sceneEditor.DuplicateSelected(app, m_selection, m_undoHistory, error) == nullptr)
        {
            return "ERR " + error;
        }
        m_editRecorder.Reset();
        return std::string("OK duplicated=") + EditorObjectKindName(m_selection.kind);
    }

    StaticModel* EditorWindows::ResolveSliceTarget(ApplicationCore& app, StaticModel* model, std::string& error) const
    {
        if (m_playSession.IsPlaying())
        {
            error = "stop playing first";
            return nullptr;
        }
        if (model == nullptr)
        {
            // A scene reload frees the selected object; Draw (which validates it) may not have run since.
            if (m_selection.kind != EditorObjectKind::StaticModel || m_selection.object == nullptr
                || m_selection.sceneGeneration != app.GetSceneGeneration())
            {
                error = "select a static model first";
                return nullptr;
            }
            model = static_cast<StaticModel*>(m_selection.object);
        }
        const std::vector<StaticModel*> models = app.GetStaticModels();
        if (std::find(models.begin(), models.end(), model) == models.end())
        {
            error = "the model is not in the scene";
            return nullptr;
        }
        return model;
    }

    void EditorWindows::AdoptSlicePieces(ApplicationCore& app, StaticModel& model, const StaticModelSliceReport& report)
    {
        for (size_t i = 1; i < report.pieces.size(); ++i)
        {
            m_sceneEditor.MarkSpawned(report.pieces[i]);
        }
        m_undoHistory.Clear();
        m_editRecorder.Reset();
        // Re-select so the Details panel re-reads the changed transform.
        m_selection.Select(EditorObjectKind::StaticModel, &model, app.GetSceneGeneration());
    }

    std::string EditorWindows::SliceModel(ApplicationCore& app, StaticModel* model, const float worldPoint[3],
                                          const float worldNormal[3], const StaticModelSliceOptions& options,
                                          StaticModelSliceReport& report)
    {
        std::string error;
        StaticModel* target = ResolveSliceTarget(app, model, error);
        if (target == nullptr)
        {
            return "ERR " + error;
        }
        if (!SliceStaticModel(app, *target, worldPoint, worldNormal, options, report))
        {
            return "ERR " + report.error;
        }
        AdoptSlicePieces(app, *target, report);
        return "OK sliced pieces=" + std::to_string(report.pieces.size());
    }

    std::string EditorWindows::FractureModel(ApplicationCore& app, StaticModel* model,
                                             const StaticModelFractureOptions& options, StaticModelSliceReport& report)
    {
        std::string error;
        StaticModel* target = ResolveSliceTarget(app, model, error);
        if (target == nullptr)
        {
            return "ERR " + error;
        }
        if (!FractureStaticModel(app, *target, options, report))
        {
            return "ERR " + report.error;
        }
        AdoptSlicePieces(app, *target, report);
        return "OK fractured pieces=" + std::to_string(report.pieces.size());
    }

    std::string EditorWindows::CutModelByStroke(ApplicationCore& app, StaticModel* model, const StaticModelStrokeCut& stroke,
                                                const StaticModelSliceOptions& options, StaticModelSliceReport& report)
    {
        std::string error;
        StaticModel* target = ResolveSliceTarget(app, model, error);
        if (target == nullptr)
        {
            return "ERR " + error;
        }
        if (!CutStaticModelByStroke(app, *target, stroke, options, report))
        {
            return "ERR " + report.error;
        }
        AdoptSlicePieces(app, *target, report);
        return "OK cut pieces=" + std::to_string(report.pieces.size());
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
        if (editKeys && ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_D) && !ImGui::GetIO().WantCaptureKeyboard
            && CanDuplicateSelection(app))
        {
            DuplicateSelection(app);
        }

        SceneHierarchyPanel::ValidateSelection(app, m_selection);
        // Shown with the editor hidden or playing too: it replaces the apps' own FPS lines.
        m_statsOverlay.Draw(app);
        const bool editing = IsVisible() && !m_playSession.IsPlaying();
        if (editing)
        {
            // Icons, then the outline, then the gizmo on top (all go to the background draw list).
            m_viewportIcons.Draw(app, m_selection);
            m_selectionOverlay.Draw(app, m_selection);
        }
        if (!editing)
        {
            m_strokeCut.Disarm();
        }
        const bool strokeCutting = editing && m_strokeCut.IsArmed();
        m_gizmo.Draw(app, m_selection, editing && !strokeCutting);

        if (editing)
        {
            const ImGuiIO& io = ImGui::GetIO();
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            {
                m_pressOnGizmo = m_gizmo.ConsumedClick();
            }
            const bool strokeOwnsMouse = m_strokeCut.Update(app, *this);
            if (!io.WantCaptureMouse && !m_pressOnGizmo && !m_pickingSuppressed && !strokeOwnsMouse
                && ImGui::IsMouseReleased(ImGuiMouseButton_Left)
                && io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] < CLICK_DRAG_LIMIT_SQ)
            {
                float x = 0.0f;
                float y = 0.0f;
                app.GetActiveView().ToViewPixels(io.MousePos.x, io.MousePos.y, x, y);
                PickAt(app, x, y);
                SceneHierarchyPanel::ValidateSelection(app, m_selection);
            }
        }
        UI::MaximizeState& maximize = ImGuiCoordinator::Instance().Maximize();
        if (!IsVisible())
        {
            maximize.Restore();
            return;
        }
        bool resetLayout = false;
        if (m_playSession.IsPlayingFullWindow())
        {
            // Full-window Play: no menu, panels or dock layout, only Stop over the game image.
            maximize.Restore();
            m_playToolbar.Draw(app, m_playSession, m_gizmo, 0);
            return;
        }
        HandleMaximizeKeys(maximize);
        m_mainMenu.Draw(app, ImGuiCoordinator::Instance().Panels(), m_showHierarchy, m_showInspector, m_showContentBrowser,
                        resetLayout);
        if (resetLayout)
        {
            RequestLayoutReset();
        }
        // While something is maximized the dock space is only kept alive: its central node keeps its
        // old rect, so the toolbar centres on the work area instead, and the layout is left alone.
        const ImGuiID dockSpaceId = maximize.IsActive() ? 0 : ImGuiCoordinator::Instance().GetDockSpaceId();
        if (!maximize.IsActive())
        {
            std::vector<std::string> appPanels;
            for (const UI::PanelInfo& panel : ImGuiCoordinator::Instance().Panels().List())
            {
                appPanels.push_back(panel.name);
            }
            m_dockLayout.Apply(dockSpaceId, appPanels);
        }
        if (!maximize.IsActive() || maximize.IsView())
        {
            m_playToolbar.Draw(app, m_playSession, m_gizmo, dockSpaceId);
        }
        const bool playing = m_playSession.IsPlaying();
        ImGui::BeginDisabled(playing);
        if (maximize.IsActive())
        {
            DrawMaximizedEditorPanel(app, maximize);
        }
        else
        {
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
        }
        ImGui::EndDisabled();
        if (playing)
        {
            m_editRecorder.Reset();
        }
        else
        {
            const bool inspectorShown = maximize.IsActive() ? maximize.IsPanel(ObjectInspectorPanel::WINDOW_NAME) : m_showInspector;
            const bool interacting = m_gizmo.IsUsing() || (inspectorShown && m_inspector.IsEditing());
            m_editRecorder.Tick(app, m_selection, interacting, m_undoHistory);
        }
    }

    bool* EditorWindows::EditorPanelOpenFlag(const std::string& name)
    {
        if (name == SceneHierarchyPanel::WINDOW_NAME)
        {
            return &m_showHierarchy;
        }
        if (name == ObjectInspectorPanel::WINDOW_NAME)
        {
            return &m_showInspector;
        }
        if (name == ContentBrowserPanel::WINDOW_NAME)
        {
            return &m_showContentBrowser;
        }
        return nullptr;
    }

    bool EditorWindows::IsMaximizable(const std::string& name) const
    {
        if (name == UI::MaximizeState::VIEW || name == SceneHierarchyPanel::WINDOW_NAME
            || name == ObjectInspectorPanel::WINDOW_NAME || name == ContentBrowserPanel::WINDOW_NAME)
        {
            return true;
        }
        for (const UI::PanelInfo& panel : ImGuiCoordinator::Instance().Panels().List())
        {
            if (panel.name == name)
            {
                return true;
            }
        }
        return false;
    }

    std::string EditorWindows::MaximizeTargetUnderMouse() const
    {
        // The root of the hovered window: a docked panel is its own root, a child region belongs to its panel.
        const ImGuiContext& context = *ImGui::GetCurrentContext();
        const ImGuiWindow* hovered = context.HoveredWindow != nullptr ? context.HoveredWindow->RootWindow : nullptr;
        if (hovered == nullptr)
        {
            return UI::MaximizeState::VIEW;
        }
        const std::string name = hovered->Name;
        // The dock space host and the toolbars that float over the 3D view count as the view.
        if (name.rfind("WindowOverViewport_", 0) == 0 || name.rfind("##Editor", 0) == 0)
        {
            return UI::MaximizeState::VIEW;
        }
        return IsMaximizable(name) ? name : std::string();
    }

    void EditorWindows::HandleMaximizeKeys(UI::MaximizeState& maximize)
    {
        const ImGuiIO& io = ImGui::GetIO();
        if (io.WantTextInput)
        {
            return;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_F11, false))
        {
            maximize.Toggle(UI::MaximizeState::VIEW);
        }
        // Unity's Shift+Space: maximize what is under the mouse, or restore.
        if (ImGui::IsKeyChordPressed(ImGuiMod_Shift | ImGuiKey_Space))
        {
            if (maximize.IsActive())
            {
                maximize.Restore();
            }
            else
            {
                const std::string target = MaximizeTargetUnderMouse();
                if (!target.empty())
                {
                    maximize.Request(target);
                }
            }
        }
        if (maximize.IsActive() && ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        {
            maximize.Restore();
        }
    }

    void EditorWindows::DrawMaximizedEditorPanel(ApplicationCore& app, UI::MaximizeState& maximize)
    {
        if (maximize.IsPanel(SceneHierarchyPanel::WINDOW_NAME))
        {
            if (UI::BeginMaximizedWindow(SceneHierarchyPanel::WINDOW_NAME, maximize))
            {
                m_hierarchy.DrawContents(app, m_selection);
            }
            ImGui::End();
        }
        else if (maximize.IsPanel(ObjectInspectorPanel::WINDOW_NAME))
        {
            if (UI::BeginMaximizedWindow(ObjectInspectorPanel::WINDOW_NAME, maximize))
            {
                m_inspector.DrawContents(app, m_selection);
            }
            ImGui::End();
        }
        else if (maximize.IsPanel(ContentBrowserPanel::WINDOW_NAME))
        {
            if (UI::BeginMaximizedWindow(ContentBrowserPanel::WINDOW_NAME, maximize))
            {
                m_contentBrowser.DrawContents(app, m_selection);
            }
            ImGui::End();
        }
    }
}
