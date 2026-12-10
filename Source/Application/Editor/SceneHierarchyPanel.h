#pragma once

#include "Application/Editor/EditorSelection.h"

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
}

namespace SasamiEngine::inline Application::Editor
{
    // "WorldObjects" window (UE calls it Outliner, Unity Hierarchy): lists the directional light, point / spot lights, static / skinned models and
    // cameras of the ApplicationCore, and writes the clicked entry into the selection. "+ Add" and a
    // right click on empty space add objects; a right click on an entry offers Delete (EditorSceneEditor).
    class SceneHierarchyPanel
    {
    public:
        static constexpr const char* WINDOW_NAME = "WorldObjects";

        // Drops the selection when the scene was reloaded or the object is no longer listed.
        static void ValidateSelection(ApplicationCore& app, EditorSelection& selection);

        // Draws the window (Begin/End inside). `open` is the window's close button state.
        void Draw(ApplicationCore& app, EditorSelection& selection, bool* open);
        // The window body only, for a window begun elsewhere (the maximized panel).
        void DrawContents(ApplicationCore& app, EditorSelection& selection);

        // Point Light / Spot Light / Camera / Static Model items, shared with the main menu's Add menu.
        static void DrawAddMenuItems(ApplicationCore& app);
    };
}

namespace SasamiEngine::inline Application { using namespace Editor; }
