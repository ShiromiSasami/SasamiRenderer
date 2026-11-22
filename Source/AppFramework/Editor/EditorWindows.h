#pragma once

#include "AppFramework/Editor/ContentBrowserPanel.h"
#include "AppFramework/Editor/EditorDockLayout.h"
#include "AppFramework/Editor/EditorEditRecorder.h"
#include "AppFramework/Editor/EditorGizmo.h"
#include "AppFramework/Editor/EditorMainMenu.h"
#include "AppFramework/Editor/EditorPlaySession.h"
#include "AppFramework/Editor/EditorPlayToolbar.h"
#include "AppFramework/Editor/EditorSceneEditor.h"
#include "AppFramework/Editor/EditorSelection.h"
#include "AppFramework/Editor/EditorSelectionOverlay.h"
#include "AppFramework/Editor/EditorUndoHistory.h"
#include "AppFramework/Editor/ObjectInspectorPanel.h"
#include "AppFramework/Editor/SceneHierarchyPanel.h"

#include <cstdint>
#include <string>

namespace SasamiEngine::App
{
    class ApplicationCore;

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
    // off, and Stop restores the scene.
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

        ContentBrowserPanel& ContentBrowser() { return m_contentBrowser; }
        void SetContentBrowserOpen(bool open) { m_showContentBrowser = open; }
        bool IsContentBrowserOpen() const { return m_showContentBrowser; }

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
        EditorSceneEditor& SceneEditor() { return m_sceneEditor; }

    private:
        EditorSelection m_selection;
        SceneHierarchyPanel m_hierarchy;
        ObjectInspectorPanel m_inspector;
        ContentBrowserPanel m_contentBrowser;
        EditorSelectionOverlay m_selectionOverlay;
        EditorMainMenu m_mainMenu;
        EditorPlaySession m_playSession;
        EditorPlayToolbar m_playToolbar;
        EditorDockLayout m_dockLayout;
        EditorGizmo m_gizmo;
        EditorUndoHistory m_undoHistory;
        EditorEditRecorder m_editRecorder;
        EditorSceneEditor m_sceneEditor;
        uint64_t m_sceneGeneration = 0;   // a scene reload clears the undo history and the editor-owned list
        bool m_visible = false;
        bool m_pressOnGizmo = false; // the current left press went to the gizmo, so its release does not pick
        bool m_showHierarchy = false;
        bool m_showInspector = false;
        bool m_showContentBrowser = false;
    };
}
