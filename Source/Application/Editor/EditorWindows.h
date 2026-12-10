#pragma once

#include "Application/Editor/ContentBrowserPanel.h"
#include "Application/Editor/EditorDockLayout.h"
#include "Application/Editor/EditorEditRecorder.h"
#include "Application/Editor/EditorGizmo.h"
#include "Application/Editor/EditorMainMenu.h"
#include "Application/Editor/EditorPlaySession.h"
#include "Application/Editor/EditorPlayToolbar.h"
#include "Application/Editor/EditorSceneEditor.h"
#include "Application/Editor/EditorSelection.h"
#include "Application/Editor/EditorSelectionOverlay.h"
#include "Application/Editor/EditorStatsOverlay.h"
#include "Application/Editor/EditorStrokeCutTool.h"
#include "Application/Editor/EditorUndoHistory.h"
#include "Application/Editor/EditorViewportIcons.h"
#include "Application/Editor/ObjectInspectorPanel.h"
#include "Application/Editor/SceneHierarchyPanel.h"
#include "Application/Object/StaticModelSlicer.h"
#include "Application/UI/UIMaximizeState.h"

#include <cstdint>
#include <string>

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
}

namespace SasamiEngine::inline Application::Editor
{
    // Owns the editor selection and panels; ApplicationCore registers Draw as an ImGui overlay.
    // Shown at startup unless imgui.ini says it was hidden last time (EditorStartupSettings);
    // Ctrl+E or `editor on|off` toggles it.
    // While shown, a left click in the 3D view (not over ImGui, not a drag) picks an object
    // (EditorPicking), the selection is outlined (EditorSelectionOverlay) and a main menu bar
    // (EditorMainMenu) opens and closes the registered panels. The first time the dock space is empty,
    // EditorDockLayout docks WorldObjects / Details / Content Browser in UE5's default places; Window >
    // Reset Layout or `editor layout reset` rebuilds it. Closing the panels does not hide the editor;
    // Ctrl+E / `editor off` does. EditorPlayToolbar (top centre of the 3D view) starts and stops the
    // EditorPlaySession; while playing the panels are disabled, picking and the selection outline are
    // off, and Stop restores the scene. F11 / Shift+Space maximize the view or a panel (see IsMaximizable).
    class EditorWindows
    {
    public:
        void Draw(ApplicationCore& app);

        // Showing the editor also reopens WorldObjects, Details and Content Browser.
        void SetVisible(bool visible);
        bool IsVisible() const { return m_visible; }

        EditorSelection& Selection() { return m_selection; }
        const EditorSelection& Selection() const { return m_selection; }

        // Picks at main-viewport pixel (x, y) and selects the hit, or clears on a miss. Returns the hit kind.
        EditorObjectKind PickAt(ApplicationCore& app, float x, float y);
        // While true, a left click in the viewport does not pick (an app tool such as FluidApp's
        // "Tap to blow" uses it). The gizmo and panels are unaffected.
        void SetPickingSuppressed(bool suppressed) { m_pickingSuppressed = suppressed; }

        ContentBrowserPanel& ContentBrowser() { return m_contentBrowser; }
        void SetContentBrowserOpen(bool open) { m_showContentBrowser = open; }
        bool IsContentBrowserOpen() const { return m_showContentBrowser; }
        // The open flag of WorldObjects / Details / Content Browser by window name (`editor panel`); null for other names.
        bool* EditorPanelOpenFlag(const std::string& name);

        // Re-docks the three editor panels in the default layout (and reopens them) on the next Draw.
        void RequestLayoutReset();

        EditorPlaySession& PlaySession() { return m_playSession; }
        const EditorPlaySession& PlaySession() const { return m_playSession; }

        EditorGizmo& Gizmo() { return m_gizmo; }

        // Ctrl+Z / Ctrl+Y (also Edit menu, `editor undo|redo`). False when there is nothing to do or
        // the editor is playing.
        bool Undo(ApplicationCore& app);
        bool Redo(ApplicationCore& app);
        EditorUndoHistory& UndoHistory() { return m_undoHistory; }

        // ED-0 add / delete (WorldObjects "+ Add" and context menu, Add menu, Delete key, `editor add|delete`).
        // "OK ..." or "ERR ..."; refused while playing.
        std::string AddObject(ApplicationCore& app, EditorObjectKind kind);
        std::string DeleteSelection(ApplicationCore& app);
        bool CanDeleteSelection(const ApplicationCore& app) const;
        // Copy of the selection beside it (WorldObjects context menu, Edit > Duplicate, Ctrl+D, `editor duplicate`).
        std::string DuplicateSelection(ApplicationCore& app);
        bool CanDuplicateSelection(const ApplicationCore& app) const;
        EditorSceneEditor& SceneEditor() { return m_sceneEditor; }
        EditorViewportIcons& ViewportIcons() { return m_viewportIcons; }
        EditorStatsOverlay& StatsOverlay() { return m_statsOverlay; }

        // Mesh slicing (Details "Slice", `mesh.slice` / `mesh.fracture`): cuts `model` (null = the selected
        // static model) into separate StaticModels with StaticModelSlicer. The source model keeps one piece
        // and stays selected; the new pieces are editor-owned, so they can be deleted. Not undoable: the
        // pieces have no asset path to re-create them from, and the source model's earlier undo entries
        // no longer match its meshes, so the undo history is cleared. Refused while playing (Stop would
        // restore the source model's old transform onto its re-centred piece). "OK ..." or "ERR ...".
        std::string SliceModel(ApplicationCore& app, StaticModel* model, const float worldPoint[3], const float worldNormal[3],
                               const StaticModelSliceOptions& options, StaticModelSliceReport& report);
        std::string FractureModel(ApplicationCore& app, StaticModel* model, const StaticModelFractureOptions& options,
                                  StaticModelSliceReport& report);
        // Cut along a stroke drawn on the view (EditorStrokeCutTool, `mesh.cut`); same rules as SliceModel.
        std::string CutModelByStroke(ApplicationCore& app, StaticModel* model, const StaticModelStrokeCut& stroke,
                                     const StaticModelSliceOptions& options, StaticModelSliceReport& report);
        EditorStrokeCutTool& StrokeCutTool() { return m_strokeCut; }

        // Maximize (Discord 2026-11-07): F11 toggles the 3D view over the whole work area, Shift+Space
        // maximizes the panel (or view) under the mouse and restores, Esc restores; also Window menu,
        // the view tab strip and `editor maximize`. The state lives in ImGuiCoordinator::Maximize().
        // True for UI::MaximizeState::VIEW, the editor panels and every registered app panel.
        bool IsMaximizable(const std::string& name) const;

    private:
        // "" when the window under the mouse cannot be maximized.
        std::string MaximizeTargetUnderMouse() const;
        void HandleMaximizeKeys(UI::MaximizeState& maximize);
        // The maximized editor panel's contents (WorldObjects, Details or Content Browser), if it is one.
        void DrawMaximizedEditorPanel(ApplicationCore& app, UI::MaximizeState& maximize);
        // Target check shared by SliceModel / FractureModel; null + error on failure.
        StaticModel* ResolveSliceTarget(ApplicationCore& app, StaticModel* model, std::string& error) const;
        void AdoptSlicePieces(ApplicationCore& app, StaticModel& model, const StaticModelSliceReport& report);

        EditorSelection m_selection;
        SceneHierarchyPanel m_hierarchy;
        ObjectInspectorPanel m_inspector;
        ContentBrowserPanel m_contentBrowser;
        EditorSelectionOverlay m_selectionOverlay;
        EditorViewportIcons m_viewportIcons;
        EditorStatsOverlay m_statsOverlay;
        EditorMainMenu m_mainMenu;
        EditorPlaySession m_playSession;
        EditorPlayToolbar m_playToolbar;
        EditorDockLayout m_dockLayout;
        EditorGizmo m_gizmo;
        EditorUndoHistory m_undoHistory;
        EditorEditRecorder m_editRecorder;
        EditorSceneEditor m_sceneEditor;
        EditorStrokeCutTool m_strokeCut;
        uint64_t m_sceneGeneration = 0;   // a scene reload clears the undo history and the editor-owned list
        bool m_visible = false;
        bool m_pickingSuppressed = false; // an app tool owns left clicks in the viewport (SetPickingSuppressed)
        bool m_pressOnGizmo = false; // the current left press went to the gizmo, so its release does not pick
        bool m_showHierarchy = false;
        bool m_showInspector = false;
        bool m_showContentBrowser = false;
    };
}

namespace SasamiEngine::inline Application { using namespace Editor; }
