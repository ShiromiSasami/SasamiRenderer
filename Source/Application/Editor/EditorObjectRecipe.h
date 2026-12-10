#pragma once

#include "Application/Component/MeshComponent.h"
#include "Application/Editor/EditorSceneSnapshot.h"
#include "Application/Editor/EditorSelection.h"

#include <string>

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
    class SObject;
}

namespace SasamiEngine::inline Application::Editor
{
    // Everything needed to create an editor object again after it was deleted (undo of a delete, redo
    // of an add): its kind, its editable state (EditorSceneSnapshot::CaptureObject of the original
    // object) and, for a model, the Assets/-relative file it was loaded from. Restoring the state onto
    // the new object goes through EditorSceneSnapshot::RemapObject.
    struct EditorObjectRecipe
    {
        EditorObjectKind kind = EditorObjectKind::None;
        EditorSceneSnapshot state;
        const void* stateObject = nullptr;   // the object `state` was captured from
        std::string modelPath;
        MeshComponent::ModelFormat modelFormat = MeshComponent::ModelFormat::Obj;

        // False for kinds that cannot be re-created (directional light, skinned model, None).
        static bool Capture(const ApplicationCore& app, EditorObjectKind kind, const SObject* object,
                            EditorObjectRecipe& out);
    };
}

namespace SasamiEngine::inline Application { using namespace Editor; }
