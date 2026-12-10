#include "Application/Editor/SceneHierarchyPanel.h"
#include "Application/Tools/AppTools.h"
#include "Application/Internal/RendererAccess.h"

#include "Application/ApplicationCore.h"
#include "Application/Editor/EditorWindows.h"
#include "Application/Object/Camera.h"
#include "Application/Object/PointLight.h"
#include "Application/Object/SObject.h"
#include "Application/Object/SkinnedModel.h"
#include "Application/Object/SpotLight.h"
#include "Application/Object/StaticModel.h"
#include "Renderer/Runtime/Renderer.h"
#include "imgui.h"

#include <algorithm>
#include <string>
#include <vector>
#include "Application/UI/UIParts.h"
#include "Application/UI/UIButton.h"
#include "Application/UI/UIText.h"
#include "Application/UI/UILayout.h"

namespace SasamiEngine::inline Application::Editor
{
    namespace
    {
        template <typename T>
        bool ContainsObject(const std::vector<T*>& list, const SObject* object)
        {
            return std::any_of(list.begin(), list.end(),
                [object](T* item) { return static_cast<SObject*>(item) == object; });
        }

        std::string FileNameOf(const std::string& path)
        {
            if (path.empty())
            {
                return "(procedural)";
            }
            const size_t pos = path.find_last_of("/\\");
            return pos == std::string::npos ? path : path.substr(pos + 1);
        }

        void DrawEntry(
            EditorSelection& selection,
            ApplicationCore& app,
            EditorObjectKind kind,
            SObject* object,
            size_t index,
            const std::string& label)
        {
            // Entries without an object (directional light, wind / smoke sources) are told apart by `index`.
            const bool isSelected = selection.kind == kind
                && (object != nullptr ? selection.object == object : selection.index == index);
            const uint32_t selectIndex = object != nullptr ? 0u : static_cast<uint32_t>(index);
            ImGui::PushID(static_cast<int>(static_cast<int>(kind) * 100000 + static_cast<int>(index)));
            // "###Entry" keeps the ID fixed while the hidden / paused marks come and go.
            std::string shown = label;
            if (object != nullptr && !object->IsVisible())
            {
                shown += " (hidden)";
            }
            if (object != nullptr && !object->IsUpdateEnabled())
            {
                shown += " (paused)";
            }
            shown += "###Entry";
            if (UI::Selectable(shown.c_str(), isSelected))
            {
                selection.Select(kind, object, app.GetSceneGeneration(), selectIndex);
            }
            // Right click: select it and offer Duplicate / Delete (greyed out when not allowed).
            if (ImGui::BeginPopupContextItem("EntryMenu"))
            {
                if (!isSelected)
                {
                    selection.Select(kind, object, app.GetSceneGeneration(), selectIndex);
                }
                EditorWindows& editor = Tools::GetEditorWindows(app);
                if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, editor.CanDuplicateSelection(app)))
                {
                    editor.DuplicateSelection(app);
                }
                if (ImGui::MenuItem("Delete", "Del", false, editor.CanDeleteSelection(app)))
                {
                    editor.DeleteSelection(app);
                }
                ImGui::EndPopup();
            }
            ImGui::PopID();
        }
    }

    void SceneHierarchyPanel::DrawAddMenuItems(ApplicationCore& app)
    {
        EditorWindows& editor = Tools::GetEditorWindows(app);
        const struct { EditorObjectKind kind; const char* label; } items[] = {
            { EditorObjectKind::PointLight, "Point Light" },
            { EditorObjectKind::SpotLight, "Spot Light" },
            { EditorObjectKind::Camera, "Camera" },
        };
        for (const auto& item : items)
        {
            if (ImGui::MenuItem(item.label))
            {
                editor.AddObject(app, item.kind);
            }
        }
        UI::Separator();
        if (ImGui::MenuItem("Static Model (Content Browser)..."))
        {
            editor.SetContentBrowserOpen(true);
        }
    }

    void SceneHierarchyPanel::ValidateSelection(ApplicationCore& app, EditorSelection& selection)
    {
        if (selection.IsEmpty() || selection.kind == EditorObjectKind::DirectionalLight)
        {
            return;
        }
        if (selection.sceneGeneration != app.GetSceneGeneration())
        {
            selection.Clear();
            return;
        }

        bool listed = false;
        switch (selection.kind)
        {
        case EditorObjectKind::PointLight:
            listed = ContainsObject(app.GetPointLightObjects(), selection.object);
            break;
        case EditorObjectKind::SpotLight:
            listed = ContainsObject(app.GetSpotLightObjects(), selection.object);
            break;
        case EditorObjectKind::StaticModel:
            listed = ContainsObject(app.GetStaticModels(), selection.object);
            break;
        case EditorObjectKind::SkinnedModel:
            listed = ContainsObject(app.GetSkinnedModels(), selection.object);
            break;
        case EditorObjectKind::Camera:
            listed = ContainsObject(app.GetCameraObjects(), selection.object);
            break;
        case EditorObjectKind::GIProbe:
            // A refit or a sparse-layout change can drop the grid point.
            listed = Internal::RendererAccess::Get(app).GetProbeGrid().FindStoredProbe(selection.index) >= 0;
            break;
        case EditorObjectKind::WindSource:
            // Sources with a lifetime expire on their own.
            listed = app.GetDynamicWind().Find(selection.index) != nullptr;
            break;
        case EditorObjectKind::SmokeSource:
            listed = app.GetSmokeEnabled();
            break;
        default:
            break;
        }
        if (!listed)
        {
            selection.Clear();
        }
    }

    void SceneHierarchyPanel::Draw(ApplicationCore& app, EditorSelection& selection, bool* open)
    {
        ValidateSelection(app, selection);

        ImGui::SetNextWindowPos(ImVec2(8, 40), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(260, 420), ImGuiCond_FirstUseEver);
        if (ImGui::Begin(WINDOW_NAME, open))
        {
            DrawContents(app, selection);
        }
        ImGui::End();
    }

    void SceneHierarchyPanel::DrawContents(ApplicationCore& app, EditorSelection& selection)
    {
        ValidateSelection(app, selection);

        // ED-0: "+ Add" button and a right-click menu on empty space add objects in front of the view.
        if (UI::Button("+ Add"))
        {
            ImGui::OpenPopup("AddObjectMenu");
        }
        if (ImGui::BeginPopup("AddObjectMenu"))
        {
            DrawAddMenuItems(app);
            ImGui::EndPopup();
        }
        if (ImGui::BeginPopupContextWindow("WorldObjectsMenu", ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems))
        {
            DrawAddMenuItems(app);
            ImGui::EndPopup();
        }
        UI::Separator();

        const std::vector<PointLight*> pointLights = app.GetPointLightObjects();
        const std::vector<SpotLight*> spotLights = app.GetSpotLightObjects();
        const std::vector<StaticModel*> staticModels = app.GetStaticModels();
        const std::vector<SkinnedModel*> skinnedModels = app.GetSkinnedModels();
        const std::vector<Camera*> cameras = app.GetCameraObjects();

        const std::string lightsLabel = "Lights (" + std::to_string(1 + pointLights.size() + spotLights.size()) + ")###Lights";
        if (ImGui::TreeNodeEx(lightsLabel.c_str(), ImGuiTreeNodeFlags_DefaultOpen))
        {
            DrawEntry(selection, app, EditorObjectKind::DirectionalLight, nullptr, 0, "Directional");
            for (size_t i = 0; i < pointLights.size(); ++i)
            {
                DrawEntry(selection, app, EditorObjectKind::PointLight, pointLights[i], i, "Point " + std::to_string(i));
            }
            for (size_t i = 0; i < spotLights.size(); ++i)
            {
                DrawEntry(selection, app, EditorObjectKind::SpotLight, spotLights[i], i, "Spot " + std::to_string(i));
            }
            ImGui::TreePop();
        }

        const std::string modelsLabel = "Models (" + std::to_string(staticModels.size() + skinnedModels.size()) + ")###Models";
        if (ImGui::TreeNodeEx(modelsLabel.c_str(), ImGuiTreeNodeFlags_DefaultOpen))
        {
            for (size_t i = 0; i < staticModels.size(); ++i)
            {
                DrawEntry(selection, app, EditorObjectKind::StaticModel, staticModels[i], i,
                    "Static " + std::to_string(i) + ": " + FileNameOf(staticModels[i]->GetModelPath()));
            }
            for (size_t i = 0; i < skinnedModels.size(); ++i)
            {
                DrawEntry(selection, app, EditorObjectKind::SkinnedModel, skinnedModels[i], i,
                    "Skinned " + std::to_string(i) + ": " + FileNameOf(skinnedModels[i]->SkinnedMeshComponentRef().GetAssetPath()));
            }
            ImGui::TreePop();
        }

        const std::string camerasLabel = "Cameras (" + std::to_string(cameras.size()) + ")###Cameras";
        if (ImGui::TreeNodeEx(camerasLabel.c_str(), ImGuiTreeNodeFlags_DefaultOpen))
        {
            const Camera* mainCamera = app.GetMainCamera();
            for (size_t i = 0; i < cameras.size(); ++i)
            {
                std::string label = "Camera " + std::to_string(i);
                if (cameras[i] == mainCamera)
                {
                    label += " (main)";
                }
                DrawEntry(selection, app, EditorObjectKind::Camera, cameras[i], i, label);
            }
            ImGui::TreePop();
        }

        // Run-time wind sources (fluid.wind add, FluidApp "Tap to blow") and the smoke emitter, while smoke is on.
        const std::vector<Renderer::Simulation::DynamicWindSource>& winds = app.GetDynamicWind().Sources();
        const bool smoke = app.GetSmokeEnabled();
        if (!winds.empty() || smoke)
        {
            const std::string sourcesLabel = "Sources (" + std::to_string(winds.size() + (smoke ? 1u : 0u)) + ")###Sources";
            if (ImGui::TreeNodeEx(sourcesLabel.c_str(), ImGuiTreeNodeFlags_DefaultOpen))
            {
                for (const Renderer::Simulation::DynamicWindSource& source : winds)
                {
                    DrawEntry(selection, app, EditorObjectKind::WindSource, nullptr, source.id, "Wind #" + std::to_string(source.id));
                }
                if (smoke)
                {
                    DrawEntry(selection, app, EditorObjectKind::SmokeSource, nullptr, 0, "Smoke emitter");
                }
                ImGui::TreePop();
            }
        }

        UI::Separator();
        UI::TextDisabled("Selected: %s", EditorObjectKindName(selection.kind));
    }
}
