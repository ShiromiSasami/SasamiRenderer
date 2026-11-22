#include "AppFramework/Editor/EditorSceneEditor.h"

#include "AppFramework/ApplicationCore.h"
#include "AppFramework/Editor/EditorModelSpawner.h"
#include "AppFramework/Editor/EditorObjectRecipe.h"
#include "AppFramework/Editor/EditorUndoHistory.h"
#include "AppFramework/Object/Camera.h"
#include "AppFramework/Object/PointLight.h"
#include "AppFramework/Object/SpotLight.h"
#include "AppFramework/Object/StaticModel.h"
#include "Renderer/Runtime/Renderer.h"

#include <algorithm>

namespace SasamiEngine::App
{
    namespace
    {
        template <typename T>
        bool Listed(const std::vector<T*>& list, const SObject* object)
        {
            return std::any_of(list.begin(), list.end(), [object](T* item) { return static_cast<SObject*>(item) == object; });
        }

        bool IsListed(const ApplicationCore& app, EditorObjectKind kind, const SObject* object)
        {
            switch (kind)
            {
            case EditorObjectKind::PointLight: return Listed(app.GetPointLightObjects(), object);
            case EditorObjectKind::SpotLight: return Listed(app.GetSpotLightObjects(), object);
            case EditorObjectKind::Camera: return Listed(app.GetCameraObjects(), object);
            case EditorObjectKind::StaticModel: return Listed(app.GetStaticModels(), object);
            case EditorObjectKind::SkinnedModel: return Listed(app.GetSkinnedModels(), object);
            default: return false;
            }
        }
    }

    SObject* EditorSceneEditor::CreateBlank(ApplicationCore& app, EditorObjectKind kind, const float position[3])
    {
        switch (kind)
        {
        case EditorObjectKind::PointLight:
        {
            PointLight* light = app.CreatePointLightObject();
            if (light != nullptr)
            {
                light->Transform().position = Vector3(position[0], position[1], position[2]);
            }
            return light;
        }
        case EditorObjectKind::SpotLight:
        {
            SpotLight* light = app.CreateSpotLightObject();
            if (light != nullptr)
            {
                light->Transform().position = Vector3(position[0], position[1], position[2]);
                // Aim it the way the view looks (pitched down a little), so it lights what is in front.
                const Camera* view = app.GetViewCamera();
                light->Transform().rotation.yaw = view != nullptr ? view->Yaw() : 0.0f;
                light->Transform().rotation.pitch = -0.5f;
            }
            return light;
        }
        case EditorObjectKind::Camera:
        {
            Camera* camera = app.CreateCameraObject();
            if (camera != nullptr)
            {
                camera->SetTarget(position[0], position[1], position[2]);
                if (const Camera* view = app.GetViewCamera())
                {
                    camera->SetYawPitch(view->Yaw(), view->Pitch());
                    camera->SetClipPlanes(view->NearClip(), view->FarClip());
                    camera->SetMoveSpeed(view->MoveSpeed());
                }
                m_spawned.push_back(camera);
            }
            return camera;
        }
        default:
            return nullptr;
        }
    }

    SObject* EditorSceneEditor::Add(ApplicationCore& app, EditorObjectKind kind, EditorSelection& selection,
                                    EditorUndoHistory& history, std::string& error)
    {
        float position[3];
        EditorModelSpawner::PointInFrontOfCamera(app, SPAWN_DISTANCE, position);
        SObject* object = CreateBlank(app, kind, position);
        if (object == nullptr)
        {
            error = std::string("cannot add a ") + EditorObjectKindName(kind);
            return nullptr;
        }
        app.InvalidateRenderObjects();
        EditorObjectRecipe recipe;
        if (EditorObjectRecipe::Capture(app, kind, object, recipe))
        {
            history.RecordAdd(recipe, object);
        }
        selection.Select(kind, object, app.GetSceneGeneration());
        return object;
    }

    void EditorSceneEditor::AdoptSpawned(ApplicationCore& app, EditorObjectKind kind, SObject* object,
                                         EditorUndoHistory& history)
    {
        if (object == nullptr)
        {
            return;
        }
        if (!IsSpawned(object))
        {
            m_spawned.push_back(object);
        }
        EditorObjectRecipe recipe;
        if (EditorObjectRecipe::Capture(app, kind, object, recipe))
        {
            history.RecordAdd(recipe, object);
        }
    }

    bool EditorSceneEditor::IsSpawned(const SObject* object) const
    {
        return std::find(m_spawned.begin(), m_spawned.end(), object) != m_spawned.end();
    }

    bool EditorSceneEditor::CanDelete(const ApplicationCore& app, EditorObjectKind kind, const SObject* object,
                                      std::string* reason) const
    {
        const auto fail = [reason](const char* why) {
            if (reason != nullptr)
            {
                *reason = why;
            }
            return false;
        };
        if (object == nullptr || !IsListed(app, kind, object))
        {
            return fail("nothing deletable is selected");
        }
        switch (kind)
        {
        case EditorObjectKind::PointLight:
        case EditorObjectKind::SpotLight:
            return true;
        case EditorObjectKind::Camera:
            if (object == app.GetMainCamera())
            {
                return fail("the main camera cannot be deleted");
            }
            return true;
        case EditorObjectKind::StaticModel:
            if (!IsSpawned(object))
            {
                return fail("the app owns this model (only models added in the editor can be deleted)");
            }
            return true;
        default:
            return fail("this kind cannot be deleted");
        }
    }

    bool EditorSceneEditor::DeleteSelected(ApplicationCore& app, EditorSelection& selection, EditorUndoHistory& history,
                                           std::string& error)
    {
        if (!CanDelete(app, selection.kind, selection.object, &error))
        {
            return false;
        }
        EditorObjectRecipe recipe;
        const bool undoable = EditorObjectRecipe::Capture(app, selection.kind, selection.object, recipe);
        SObject* object = selection.object;
        const EditorObjectKind kind = selection.kind;
        selection.Clear();
        if (!Destroy(app, kind, object))
        {
            error = "delete failed";
            return false;
        }
        if (undoable)
        {
            history.RecordDelete(recipe, object);
        }
        return true;
    }

    SObject* EditorSceneEditor::Instantiate(ApplicationCore& app, const EditorObjectRecipe& recipe)
    {
        SObject* object = nullptr;
        if (recipe.kind == EditorObjectKind::StaticModel)
        {
            const float origin[3] = { 0.0f, 0.0f, 0.0f };
            std::string error;
            object = EditorModelSpawner::Spawn(app, recipe.modelPath, recipe.modelFormat, origin, error);
            if (object != nullptr)
            {
                m_spawned.push_back(object);
            }
        }
        else
        {
            const float origin[3] = { 0.0f, 0.0f, 0.0f };
            object = CreateBlank(app, recipe.kind, origin);
        }
        if (object == nullptr)
        {
            return nullptr;
        }
        EditorSceneSnapshot state = recipe.state;
        state.RemapObject(recipe.stateObject, object);
        state.Restore(app);
        return object;
    }

    bool EditorSceneEditor::Destroy(ApplicationCore& app, EditorObjectKind kind, SObject* object)
    {
        if (object == nullptr || !IsListed(app, kind, object) || object == app.GetMainCamera())
        {
            return false;
        }
        if (kind == EditorObjectKind::StaticModel || kind == EditorObjectKind::SkinnedModel)
        {
            // Its vertex / index buffers may still be read by frames in flight (see ClearObjects).
            if (app.IsRendererReady())
            {
                app.GetRenderer().WaitForGPU();
            }
        }
        m_spawned.erase(std::remove(m_spawned.begin(), m_spawned.end(), object), m_spawned.end());
        if (!app.DeleteObject(object))
        {
            return false;
        }
        app.InvalidateRenderObjects();
        return true;
    }
}
