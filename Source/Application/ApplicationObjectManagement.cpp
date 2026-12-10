// ApplicationObjectManagement.cpp
// Object lifecycle, ECS registration, camera management, and scene sync for ApplicationCore.
// Extracted from ApplicationCore.cpp to separate object/ECS concerns.
#include "ApplicationCore.h"
#include <windows.h>
#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "Component/MeshComponent.h"
import Sasami.Common;
#include "Loader/AsyncAssetLoadService.h"
#include "Object/Camera.h"
#include "Object/PointLight.h"
#include "Object/SkinnedModel.h"
#include "Object/SpotLight.h"
#include "Object/StaticModel.h"
#include "Renderer/Runtime/Renderer.h"

namespace SasamiEngine::inline Application::Runtime
{
    namespace
    {
        EcsRegistry::EntityPreset ResolveObjectPreset(SObject* object)
        {
            if (dynamic_cast<StaticModel*>(object)) {
                return EcsRegistry::EntityPreset::StaticModel;
            }
            if (dynamic_cast<SkinnedModel*>(object)) {
                return EcsRegistry::EntityPreset::SkinnedModel;
            }
            if (dynamic_cast<PointLight*>(object)) {
                return EcsRegistry::EntityPreset::PointLight;
            }
            if (dynamic_cast<SpotLight*>(object)) {
                return EcsRegistry::EntityPreset::SpotLight;
            }
            if (dynamic_cast<Camera*>(object)) {
                return EcsRegistry::EntityPreset::Camera;
            }
            return EcsRegistry::EntityPreset::Generic;
        }
    }

    void ApplicationCore::RegisterObjectInEcs(SObject* object)
    {
        if (!object) {
            return;
        }

        if (m_objectEntityMap.contains(object)) {
            return;
        }

        const EntityId entity = m_ecsRegistry.CreateEntity(ResolveObjectPreset(object));
        if (entity == EcsRegistry::INVALID_ENTITY) {
            DebugLog("ApplicationCore::RegisterObjectInEcs: entity allocation failed.\n");
            return;
        }
        m_objectEntityMap.emplace(object, entity);
        m_ecsRegistry.AddComponent<ObjectRefComponent>(entity, ObjectRefComponent{ object });
    }

    void ApplicationCore::UnregisterObjectInEcs(SObject* object)
    {
        if (!object) {
            return;
        }

        const auto found = m_objectEntityMap.find(object);
        if (found == m_objectEntityMap.end()) {
            return;
        }

        m_ecsRegistry.DestroyEntity(found->second);
        m_objectEntityMap.erase(found);
    }

    std::vector<PointLight*> ApplicationCore::GetPointLightObjects() const
    {
        std::vector<PointLight*> out;
        const auto pointLightEntities = m_ecsRegistry.ViewPreset(EcsRegistry::EntityPreset::PointLight);
        out.reserve(pointLightEntities.size());
        for (const EntityId entity : pointLightEntities) {
            const auto* objectRef = m_ecsRegistry.GetComponent<ObjectRefComponent>(entity);
            if (!objectRef || !objectRef->object) {
                continue;
            }
            out.push_back(static_cast<PointLight*>(objectRef->object));
        }
        return out;
    }

    std::vector<SpotLight*> ApplicationCore::GetSpotLightObjects() const
    {
        std::vector<SpotLight*> out;
        const auto spotLightEntities = m_ecsRegistry.ViewPreset(EcsRegistry::EntityPreset::SpotLight);
        out.reserve(spotLightEntities.size());
        for (const EntityId entity : spotLightEntities) {
            const auto* objectRef = m_ecsRegistry.GetComponent<ObjectRefComponent>(entity);
            if (!objectRef || !objectRef->object) {
                continue;
            }
            out.push_back(static_cast<SpotLight*>(objectRef->object));
        }
        return out;
    }

    std::vector<StaticModel*> ApplicationCore::GetStaticModels() const
    {
        std::vector<StaticModel*> out;
        const auto entities = m_ecsRegistry.ViewPreset(EcsRegistry::EntityPreset::StaticModel);
        out.reserve(entities.size());
        for (const EntityId entity : entities) {
            const auto* objectRef = m_ecsRegistry.GetComponent<ObjectRefComponent>(entity);
            if (!objectRef || !objectRef->object) {
                continue;
            }
            out.push_back(static_cast<StaticModel*>(objectRef->object));
        }
        return out;
    }

    std::vector<SkinnedModel*> ApplicationCore::GetSkinnedModels() const
    {
        std::vector<SkinnedModel*> out;
        const auto entities = m_ecsRegistry.ViewPreset(EcsRegistry::EntityPreset::SkinnedModel);
        out.reserve(entities.size());
        for (const EntityId entity : entities) {
            const auto* objectRef = m_ecsRegistry.GetComponent<ObjectRefComponent>(entity);
            if (!objectRef || !objectRef->object) {
                continue;
            }
            out.push_back(static_cast<SkinnedModel*>(objectRef->object));
        }
        return out;
    }

    std::vector<Camera*> ApplicationCore::GetCameraObjects() const
    {
        std::vector<Camera*> out;
        const auto entities = m_ecsRegistry.ViewPreset(EcsRegistry::EntityPreset::Camera);
        out.reserve(entities.size());
        for (const EntityId entity : entities) {
            const auto* objectRef = m_ecsRegistry.GetComponent<ObjectRefComponent>(entity);
            if (!objectRef || !objectRef->object) {
                continue;
            }
            out.push_back(static_cast<Camera*>(objectRef->object));
        }
        return out;
    }

    bool ApplicationCore::SetMainCamera(Camera* camera)
    {
        if (!camera) {
            m_activeCamera = nullptr;
            return true;
        }

        const auto found = m_objectEntityMap.find(camera);
        if (found == m_objectEntityMap.end()) {
            return false;
        }
        if (m_ecsRegistry.GetPreset(found->second) != EcsRegistry::EntityPreset::Camera) {
            return false;
        }

        m_activeCamera = camera;
        return true;
    }

    bool ApplicationCore::DeleteObject(SObject* object)
    {
        if (!object) {
            return false;
        }

        const auto it = std::find_if(m_objects.begin(), m_objects.end(), [object](const std::unique_ptr<SObject>& entry) {
            return entry.get() == object;
        });
        if (it == m_objects.end()) {
            return false;
        }

        if (object == m_activeCamera) {
            m_activeCamera = nullptr;
        }
        if (m_assetLoadService) {
            if (MeshComponent* meshComponent = object->GetComponent<MeshComponent>()) {
                m_assetLoadService->CancelFor(meshComponent);
            }
        }
        for (const auto& entry : m_objects) {
            if (entry->m_parentId == object->m_id) {
                entry->m_parentId = 0;
            }
        }
        UnregisterObjectInEcs(object);
        m_objects.erase(it);
        m_objectsDirty = true;
        return true;
    }

    SObject* ApplicationCore::FindObjectById(uint64_t id) const
    {
        if (id == 0) {
            return nullptr;
        }
        for (const auto& entry : m_objects) {
            if (entry->m_id == id) {
                return entry.get();
            }
        }
        return nullptr;
    }

    bool ApplicationCore::SetObjectParent(SObject* child, SObject* parent)
    {
        if (!child || FindObjectById(child->m_id) != child) {
            return false;
        }
        if (parent) {
            if (FindObjectById(parent->m_id) != parent) {
                return false;
            }
            // Links are only made here, so the existing chain above `parent` is acyclic and ends.
            for (const SObject* ancestor = parent; ancestor; ancestor = FindObjectById(ancestor->m_parentId)) {
                if (ancestor == child) {
                    return false;
                }
            }
        }
        child->m_parentId = parent ? parent->m_id : 0;
        m_objectsDirty = true;
        return true;
    }

    void ApplicationCore::ComputeWorldMatrix(const SObject& object, float outWorld[16]) const
    {
        const auto localMatrix = [](const SObject& o, float out[16]) {
            static constexpr float IDENTITY[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
            std::copy(IDENTITY, IDENTITY + 16, out);
            if (const MeshComponent* mesh = o.GetComponent<MeshComponent>()) {
                std::copy(mesh->GetModelMatrix(), mesh->GetModelMatrix() + 16, out);
            } else if (const TransformComponent* transform = o.GetComponent<TransformComponent>()) {
                out[12] = transform->position.x;
                out[13] = transform->position.y;
                out[14] = transform->position.z;
            }
        };

        // A loop, not recursion: a scene file can describe an arbitrarily deep chain (SetObjectParent keeps it acyclic).
        localMatrix(object, outWorld);
        for (const SObject* parent = FindObjectById(object.m_parentId); parent; parent = FindObjectById(parent->m_parentId)) {
            float parentLocal[16];
            float world[16];
            localMatrix(*parent, parentLocal);
            Math::Mul4x4(outWorld, parentLocal, world);
            std::copy(world, world + 16, outWorld);
        }
    }

    bool ApplicationCore::ComputeParentWorld(const SObject& object, float outParentWorld[16]) const
    {
        const SObject* parent = FindObjectById(object.m_parentId);
        if (!parent) {
            return false;
        }
        ComputeWorldMatrix(*parent, outParentWorld);
        return true;
    }

    void ApplicationCore::ClearObjects()
    {
        if (m_assetLoadService) {
            for (const auto& entry : m_objects) {
                if (MeshComponent* meshComponent = entry->GetComponent<MeshComponent>()) {
                    m_assetLoadService->CancelFor(meshComponent);
                }
            }
        }
        // The objects about to be destroyed own GPU buffers that frames already submitted are
        // still reading, and the renderer still holds proxies pointing at them. Dropping them
        // without waiting is what took the process down a few frames after a runtime scene.load:
        // no exception, no shutdown, the log simply stopped. Shutdown already waits here for the
        // same reason (ApplicationCore::ShutdownRenderer); this path had been missed.
        if (m_renderer) {
            m_renderer->WaitForGPU();
            m_renderer->ClearRenderObjects();
        }

        m_objects.clear();
        m_activeCamera = nullptr;
        m_ecsRegistry.Clear();
        m_objectEntityMap.clear();
        m_objectsDirty = true;
        ++m_sceneGeneration;
    }

    size_t ApplicationCore::FindSubmittedMesh(const Renderer::Meshes::Mesh& topology) const
    {
        const auto& meshes = m_renderer->GetSceneSubmitter().GetMeshes();
        for (size_t i = 0; i < meshes.size(); ++i) {
            if (meshes[i].vertices.size() == topology.vertices.size() && meshes[i].indices == topology.indices) {
                return i;
            }
        }
        return SIZE_MAX;
    }

    bool ApplicationCore::UpdateSubmittedMeshVertices(size_t meshIndex, const Renderer::Meshes::Mesh& mesh)
    {
        return m_renderer->UpdateStaticMeshVertices(meshIndex, mesh.vertices.data(), mesh.vertices.size());
    }

    void ApplicationCore::SyncModelsToRenderer(RenderEngine& renderer)
    {
        // Moving a parent (a light from Details, a camera) does not mark the objects dirty, so the parent transforms the
        // last rebuild used are compared each frame. Only models with a parent are looked at.
        const auto staticModelEntities = m_ecsRegistry.ViewPreset(EcsRegistry::EntityPreset::StaticModel);
        for (size_t i = 0; i < staticModelEntities.size() && !m_objectsDirty; ++i) {
            const auto* objectRef = m_ecsRegistry.GetComponent<ObjectRefComponent>(staticModelEntities[i]);
            float parentWorld[16];
            if (!objectRef || !objectRef->object || !objectRef->object->IsVisible() ||
                !ComputeParentWorld(*objectRef->object, parentWorld)) {
                continue;
            }
            const auto found = m_submittedParentWorlds.find(objectRef->object);
            m_objectsDirty = found == m_submittedParentWorlds.end() || !std::equal(parentWorld, parentWorld + 16, found->second.begin());
        }
        if (!m_objectsDirty) {
            return;
        }

        renderer.ClearRenderObjects();
        m_submittedParentWorlds.clear();

        std::vector<RenderEngine::RenderProxy> proxies;
        for (const EntityId entity : staticModelEntities) {
            auto* objectRef = m_ecsRegistry.GetComponent<ObjectRefComponent>(entity);
            if (!objectRef || !objectRef->object) {
                continue;
            }

            auto* model = static_cast<StaticModel*>(objectRef->object);
            if (!model->IsVisible()) {
                continue;
            }
            float parentWorld[16];
            const bool hasParent = ComputeParentWorld(*model, parentWorld);
            if (hasParent) {
                std::copy(parentWorld, parentWorld + 16, m_submittedParentWorlds[model].begin());
            }
            auto modelProxies = model->BuildRenderProxies(hasParent ? parentWorld : nullptr);
            proxies.reserve(proxies.size() + modelProxies.size());
            for (auto& proxy : modelProxies) {
                proxies.push_back(std::move(proxy));
            }
        }

        if (!proxies.empty()) {
            renderer.SubmitRenderProxies(std::move(proxies));
        }
        m_objectsDirty = false;
    }

    void ApplicationCore::SyncSkinnedModelsToRenderer(RenderEngine& renderer)
    {
        std::vector<RenderEngine::SkinnedRenderProxy> proxies;
        const auto skinnedModelEntities = m_ecsRegistry.ViewPreset(EcsRegistry::EntityPreset::SkinnedModel);
        for (const EntityId entity : skinnedModelEntities) {
            auto* objectRef = m_ecsRegistry.GetComponent<ObjectRefComponent>(entity);
            if (!objectRef || !objectRef->object) {
                continue;
            }

            auto* model = static_cast<SkinnedModel*>(objectRef->object);
            // Update and draw are decided separately: a hidden model keeps animating, a paused one is drawn in its last pose.
            if (model->IsUpdateEnabled()) {
                model->UpdateAnimation(m_deltaTime);
            }
            if (!model->IsVisible()) {
                continue;
            }
            auto modelProxies = model->BuildRenderProxies();
            proxies.reserve(proxies.size() + modelProxies.size());
            for (auto& proxy : modelProxies) {
                proxies.push_back(std::move(proxy));
            }
        }

        renderer.SubmitSkinnedRenderProxies(std::move(proxies));
    }

    void ApplicationCore::SyncLightObjectsToRenderer(RenderEngine& renderer) const
    {
        std::vector<RenderEngine::PointLight> pointLights;
        std::vector<RenderEngine::SpotLight> spotLights;
        const auto pointLightEntities = m_ecsRegistry.ViewPreset(EcsRegistry::EntityPreset::PointLight);
        const auto spotLightEntities = m_ecsRegistry.ViewPreset(EcsRegistry::EntityPreset::SpotLight);
        pointLights.reserve(pointLightEntities.size());
        spotLights.reserve(spotLightEntities.size());

        for (const EntityId entity : pointLightEntities) {
            const auto* objectRef = m_ecsRegistry.GetComponent<ObjectRefComponent>(entity);
            if (!objectRef || !objectRef->object) {
                continue;
            }
            const auto* point = static_cast<const PointLight*>(objectRef->object);
            if (!point->IsVisible()) {
                continue;
            }
            pointLights.push_back(point->BuildRenderLightProxy());
            float parentWorld[16];
            if (ComputeParentWorld(*point, parentWorld)) {
                const float local[3] = { pointLights.back().pos[0], pointLights.back().pos[1], pointLights.back().pos[2] };
                Math::TransformPoint(parentWorld, local, pointLights.back().pos);
            }
            // LoadIesProfile reads a path once and caches the slot (or the failure) afterwards.
            if (!point->IesProfilePath().empty()) {
                pointLights.back().iesProfile = renderer.LoadIesProfile(point->IesProfilePath());
            }
        }

        for (const EntityId entity : spotLightEntities) {
            const auto* objectRef = m_ecsRegistry.GetComponent<ObjectRefComponent>(entity);
            if (!objectRef || !objectRef->object) {
                continue;
            }
            const auto* spot = static_cast<const SpotLight*>(objectRef->object);
            if (!spot->IsVisible()) {
                continue;
            }
            spotLights.push_back(spot->BuildRenderLightProxy());
            // Only the position follows the parent; yaw / pitch stay in world space.
            float parentWorld[16];
            if (ComputeParentWorld(*spot, parentWorld)) {
                const float local[3] = { spotLights.back().pos[0], spotLights.back().pos[1], spotLights.back().pos[2] };
                Math::TransformPoint(parentWorld, local, spotLights.back().pos);
            }
            if (!spot->IesProfilePath().empty()) {
                spotLights.back().iesProfile = renderer.LoadIesProfile(spot->IesProfilePath());
            }
        }

        m_fireworks.AppendLights(pointLights);
        renderer.GetPointLights() = std::move(pointLights);
        renderer.GetSpotLights() = std::move(spotLights);
    }

    void ApplicationCore::TickFireworks(float deltaTime)
    {
        if (!m_renderer || (!m_fireworks.HasLiveShells() && m_fireworks.AutoInterval() <= 0.0f && m_fireworkLiveSprites == 0)) {
            return;
        }
        m_fireworks.Update(deltaTime);
        // Sprite buffers follow maxStars. A failed resize is not retried every frame (it waits for the GPU);
        // the lights keep working without the sprites.
        const uint32_t capacity = m_fireworks.GetSettings().maxStars;
        if (capacity != m_fireworkCapacityTried) {
            m_fireworkCapacityTried = capacity;
            if (!m_renderer->SetFireworkSpriteCapacity(capacity)) {
                DebugLog(("[Fireworks] sprite capacity " + std::to_string(capacity) +
                          " could not be set; stars are not drawn.\n").c_str());
            }
        }
        if (m_renderer->GetFireworkSpriteCapacity() != capacity) {
            return;
        }
        const uint32_t live = m_fireworks.BuildSpriteVertices(m_fireworkVertices, capacity);
        if (m_renderer->UpdateFireworkSprites(m_fireworkVertices.data(), m_fireworkVertices.size(), live)) {
            m_fireworkLiveSprites = live;
        }
    }

} // namespace SasamiEngine::Application
