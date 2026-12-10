#pragma once

#include <cstdint>
#include <memory>
#include <typeindex>
#include <unordered_map>
#include <utility>

#include "Application/Component/IComponent.h"

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }

    class SObject
    {
    public:
        virtual ~SObject() = default;

        // Stable across save / load (`id =` in a v2 scene); ApplicationCore::CreateObject hands out a fresh one
        // and never reuses it within a run. ParentId is another object's id, 0 for a root; it changes only
        // through ApplicationCore::SetObjectParent, which rejects cycles.
        uint64_t GetId() const { return m_id; }
        uint64_t GetParentId() const { return m_parentId; }

        // Two independent switches; neither removes the object. Visible: drawn / lights the scene /
        // pickable in the view. UpdateEnabled: advanced each frame (skinned animation today). A hidden
        // object keeps updating, and one with updates off stays drawn as it was. Static models need
        // ApplicationCore::InvalidateRenderObjects after SetVisible.
        bool IsVisible() const { return m_visible; }
        void SetVisible(bool visible) { m_visible = visible; }
        bool IsUpdateEnabled() const { return m_updateEnabled; }
        void SetUpdateEnabled(bool enabled) { m_updateEnabled = enabled; }

        template<ComponentType TComponent, typename... TArgs>
        TComponent& AddComponent(TArgs&&... args)
        {
            const std::type_index key(typeid(TComponent));
            const auto existing = m_components.find(key);
            if (existing != m_components.end()) {
                return *static_cast<TComponent*>(existing->second.get());
            }

            std::unique_ptr<TComponent> component =
                std::make_unique<TComponent>(std::forward<TArgs>(args)...);
            TComponent* componentRaw = component.get();
            m_components.emplace(key, std::move(component));
            return *componentRaw;
        }

        template<ComponentType TComponent>
        TComponent* GetComponent()
        {
            const std::type_index key(typeid(TComponent));
            const auto found = m_components.find(key);
            if (found == m_components.end()) {
                return nullptr;
            }
            return static_cast<TComponent*>(found->second.get());
        }

        template<ComponentType TComponent>
        const TComponent* GetComponent() const
        {
            const std::type_index key(typeid(TComponent));
            const auto found = m_components.find(key);
            if (found == m_components.end()) {
                return nullptr;
            }
            return static_cast<const TComponent*>(found->second.get());
        }

        template<ComponentType TComponent>
        bool HasComponent() const
        {
            const std::type_index key(typeid(TComponent));
            return m_components.find(key) != m_components.end();
        }

    private:
        friend class Runtime::ApplicationCore;
        uint64_t m_id = 0;
        uint64_t m_parentId = 0;
        bool m_visible = true;
        bool m_updateEnabled = true;
        std::unordered_map<std::type_index, std::unique_ptr<IComponent>> m_components;
    };
}
