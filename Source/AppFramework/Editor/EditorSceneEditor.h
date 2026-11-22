#pragma once

#include "AppFramework/Editor/EditorSelection.h"
#include "AppFramework/Editor/IEditorObjectLifecycle.h"

#include <string>
#include <vector>

namespace SasamiEngine::App
{
    class ApplicationCore;
    class EditorUndoHistory;

    // ED-0: adds and deletes scene objects from the editor (WorldObjects "+ Add" / context menu, the
    // Add menu, Delete key, `editor add|delete`), with undo. New objects are placed SPAWN_DISTANCE in
    // front of the view camera and selected.
    //
    // What may be deleted: point / spot lights; cameras other than the main camera; models only when
    // the editor created them (Content Browser, or re-created by undo). Apps keep raw pointers to the
    // main camera and to the models they create, so deleting those would leave the app dangling.
    // Deleting a static model waits for the GPU first (its buffers may still be in flight).
    class EditorSceneEditor : public IEditorObjectLifecycle
    {
    public:
        static constexpr float SPAWN_DISTANCE = 3.0f;

        // kind: PointLight, SpotLight or Camera. Returns the new object or null (error set).
        SObject* Add(ApplicationCore& app, EditorObjectKind kind, EditorSelection& selection, EditorUndoHistory& history,
                     std::string& error);
        // Records an object another editor path created (Content Browser model) as editor-owned + undoable.
        void AdoptSpawned(ApplicationCore& app, EditorObjectKind kind, SObject* object, EditorUndoHistory& history);

        bool CanDelete(const ApplicationCore& app, EditorObjectKind kind, const SObject* object, std::string* reason) const;
        bool DeleteSelected(ApplicationCore& app, EditorSelection& selection, EditorUndoHistory& history,
                            std::string& error);

        SObject* Instantiate(ApplicationCore& app, const EditorObjectRecipe& recipe) override;
        bool Destroy(ApplicationCore& app, EditorObjectKind kind, SObject* object) override;

        size_t SpawnedCount() const { return m_spawned.size(); }

    private:
        SObject* CreateBlank(ApplicationCore& app, EditorObjectKind kind, const float position[3]);
        bool IsSpawned(const SObject* object) const;

        std::vector<const SObject*> m_spawned;  // editor-created models and cameras (deletable)
    };
}
