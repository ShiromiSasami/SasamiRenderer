#pragma once

#include "Application/Editor/EditorSelection.h"
#include "Application/Light/DirectionalLight.h"
import Sasami.Common;

#include <array>
#include <cstdint>
#include <vector>

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
    class Camera;
    class PointLight;
    class SkinnedModel;
    class SpotLight;
    class StaticModel;
}

namespace SasamiEngine::inline Application::Editor
{
    struct EditorSceneRestoreReport
    {
        uint32_t restored = 0;  // objects written back
        uint32_t missing = 0;   // captured objects that no longer exist (skipped)
        uint32_t added = 0;     // objects that exist now but were not captured (left as they are)
    };

    // Copy of the editable scene state (what the Inspector edits): model matrices, point/spot light
    // transform/colour/intensity/range/angles, the Visible / Update flags of models and lights, the directional light, every camera's orbit state,
    // the dynamic wind sources (matched by id) and the smoke emitter.
    // Restore writes it back to the objects that still exist; objects are matched by pointer, and the
    // pointer is only dereferenced after it is found in the application's current object lists.
    // Objects created after Capture are not removed (known limitation of the play session).
    class EditorSceneSnapshot
    {
    public:
        void Capture(const ApplicationCore& app);
        // Only the one object an editor edit touches (undo, EditorUndoHistory): `object` for models,
        // lights and cameras, the directional light for EditorObjectKind::DirectionalLight, the wind
        // source with id `index` for WindSource, the smoke emitter for SmokeSource. Restore then
        // writes back just that object and leaves everything else alone.
        void CaptureObject(const ApplicationCore& app, EditorObjectKind kind, const void* object, uint32_t index = 0);
        EditorSceneRestoreReport Restore(ApplicationCore& app) const;
        // Same captured objects with bit-identical values.
        bool SameAs(const EditorSceneSnapshot& other) const;
        bool IsEmpty() const { return !m_captured; }
        // Points the captured state of `from` at `to` (an object re-created by undo / redo of a delete).
        void RemapObject(const void* from, const void* to);
        void Clear();

    private:
        // SObject::IsVisible / IsUpdateEnabled.
        struct ActiveFlags
        {
            bool visible = true;
            bool updateEnabled = true;
            bool operator==(const ActiveFlags&) const = default;
        };
        struct ModelState
        {
            const void* object = nullptr;
            std::array<float, 16> matrix{};
            ActiveFlags flags;
        };
        struct LightState
        {
            const void* object = nullptr;
            ActiveFlags flags;
            Vector3 position;
            Rotation3 rotation;
            std::array<float, 4> color{};
            float intensity = 0.0f;
            float range = 0.0f;
            float innerAngle = 0.0f;
            float outerAngle = 0.0f;
        };
        struct CameraState
        {
            const Camera* object = nullptr;
            Vector3 target;
            float yaw = 0.0f;
            float pitch = 0.0f;
            float distance = 0.0f;
            float nearClip = 0.0f;
            float farClip = 0.0f;
            float moveSpeed = 0.0f;
        };

        // A DynamicWindSources entry, matched by id. Age is not kept: a restored source keeps its
        // current age, and one that expired meanwhile counts as missing.
        struct WindState
        {
            uint32_t id = 0;
            std::array<float, 3> position{};
            float radius = 0.0f;
            std::array<float, 3> velocity{};
            float lifetime = 0.0f;
        };
        struct SmokeState
        {
            std::array<float, 3> position{};
            float radius = 0.0f;
            bool active = false;
        };

        bool m_captured = false;
        bool m_hasDirectionalLight = false;
        bool m_hasSmoke = false;
        std::vector<WindState> m_winds;
        SmokeState m_smoke;
        std::vector<ModelState> m_staticModels;
        std::vector<ModelState> m_skinnedModels;
        std::vector<LightState> m_pointLights;
        std::vector<LightState> m_spotLights;
        std::vector<CameraState> m_cameras;
        DirectionalLight m_directionalLight;
    };
}

namespace SasamiEngine::inline Application { using namespace Editor; }
