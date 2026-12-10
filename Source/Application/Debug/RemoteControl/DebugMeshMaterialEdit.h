#pragma once

#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Application/ApplicationCore.h"
#include "Application/Object/SkinnedModel.h"
#include "Application/Object/StaticModel.h"
#include "Renderer/Scene/SurfaceMaterial.h"

#include <algorithm>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

// Mesh selection and material editing shared by the commands that switch the shading model of listed meshes
// (sss.apply, clearcoat.apply): mesh=<i,..>|all [model=<i> | skinned=<i>].
namespace SasamiEngine::inline Application::Debug
{
    struct MeshMaterialTarget
    {
        bool allMeshes = false;
        std::vector<size_t> meshes;
        std::optional<size_t> modelIndex;
        std::optional<size_t> skinnedIndex;

        // mesh= / model= / skinned=. nullopt when the key is none of these, "" when consumed, else the ERR reply.
        std::optional<std::string> ParseArg(const std::string& key, const std::string& value)
        {
            if (key == "mesh") {
                if (value == "all") {
                    allMeshes = true;
                    return std::string();
                }
                std::istringstream in(value);
                std::string item;
                while (std::getline(in, item, ',')) {
                    const std::optional<uint32_t> index = ParseUintInRange(item, 0u, 65535u);
                    if (!index) {
                        return std::string("ERR mesh must be all or a list like 0,3,7");
                    }
                    meshes.push_back(*index);
                }
                if (meshes.empty()) {
                    return std::string("ERR mesh must be all or a list like 0,3,7");
                }
                return std::string();
            }
            if (key == "model" || key == "skinned") {
                const std::optional<uint32_t> index = ParseUintInRange(value, 0u, 65535u);
                if (!index) {
                    return "ERR " + key + " must be an index";
                }
                (key == "model" ? modelIndex : skinnedIndex) = *index;
                return std::string();
            }
            return std::nullopt;
        }

        bool IsComplete() const { return (allMeshes || !meshes.empty()) && !(modelIndex && skinnedIndex); }

        bool Lists(size_t meshIndex) const
        {
            return allMeshes || std::find(meshes.begin(), meshes.end(), meshIndex) != meshes.end();
        }
    };

    // Checks before anything changes: every listed mesh exists, and refuse(material, meshIndex) returns "" for each
    // listed mesh (else its ERR reply). Then edit(material) runs on every listed mesh. Returns the ERR reply, or
    // "OK model=<i>" / "OK skinned=<i>" with `changed` meshes. Static proxies are rebuilt; skinned ones follow by
    // themselves every frame.
    template <typename Refuse, typename Edit>
    std::string ApplyMeshMaterials(ApplicationCore& app, const MeshMaterialTarget& target, Refuse refuse, Edit edit,
                                   size_t& changed)
    {
        changed = 0;
        // StaticModel and SkinnedMeshComponent share GetMaterial / SetMaterial.
        auto validate = [&](auto& model) -> std::string {
            size_t count = 0;
            for (; model.GetMaterial(count); ++count) {
                if (target.Lists(count)) {
                    if (std::string error = refuse(*model.GetMaterial(count), count); !error.empty()) {
                        return error;
                    }
                }
            }
            for (const size_t meshIndex : target.meshes) {
                if (meshIndex >= count) {
                    return "ERR mesh " + std::to_string(meshIndex) + " out of range (meshes=" + std::to_string(count) + ")";
                }
            }
            return {};
        };
        auto apply = [&](auto& model) {
            for (size_t meshIndex = 0;; ++meshIndex) {
                const Renderer::SurfaceMaterial* current = model.GetMaterial(meshIndex);
                if (!current) {
                    break;
                }
                if (!target.Lists(meshIndex)) {
                    continue;
                }
                Renderer::SurfaceMaterial material = *current;
                edit(material);
                if (model.SetMaterial(meshIndex, material)) {
                    ++changed;
                }
            }
        };

        if (target.skinnedIndex) {
            const std::vector<SkinnedModel*> skinned = app.GetSkinnedModels();
            if (*target.skinnedIndex >= skinned.size() || !skinned[*target.skinnedIndex]) {
                return "ERR skinned index out of range";
            }
            auto& component = skinned[*target.skinnedIndex]->SkinnedMeshComponentRef();
            if (const std::string error = validate(component); !error.empty()) {
                return error;
            }
            apply(component);
            return "OK skinned=" + std::to_string(*target.skinnedIndex);
        }
        const std::vector<StaticModel*> models = app.GetStaticModels();
        const size_t index = target.modelIndex.value_or(0);
        if (index >= models.size() || !models[index]) {
            return "ERR model index out of range";
        }
        if (const std::string error = validate(*models[index]); !error.empty()) {
            return error;
        }
        apply(*models[index]);
        // The material is baked into the static proxies, so they must be rebuilt.
        app.InvalidateRenderObjects();
        return "OK model=" + std::to_string(index);
    }
}
