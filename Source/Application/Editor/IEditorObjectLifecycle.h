#pragma once

#include "Application/Editor/EditorSelection.h"

namespace SasamiEngine::Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
    class SObject;
}

namespace SasamiEngine::Application::Editor
{
    struct EditorObjectRecipe;

    // What EditorUndoHistory needs to undo / redo an add or a delete (EditorSceneEditor implements it).
    class IEditorObjectLifecycle
    {
    public:
        virtual ~IEditorObjectLifecycle() = default;
        // Creates the object again with the recipe's state; null on failure.
        virtual SObject* Instantiate(ApplicationCore& app, const EditorObjectRecipe& recipe) = 0;
        // Removes the object from the scene; false when it is no longer there.
        virtual bool Destroy(ApplicationCore& app, EditorObjectKind kind, SObject* object) = 0;
    };
}

namespace SasamiEngine::Application { using namespace Editor; }
