#pragma once

#include <cstdint>

namespace SasamiEngine::inline Application
{
    class SObject;
}

namespace SasamiEngine::inline Application::Editor
{
    enum class EditorObjectKind : uint8_t
    {
        None,
        StaticModel,
        SkinnedModel,
        PointLight,
        SpotLight,
        Camera,
        DirectionalLight,  // the app's single value-type light; object stays null
        GIProbe,           // a GI probe grid point (`index`); object stays null
        WindSource,        // a DynamicWindSources entry (`index` = its id); object stays null
        SmokeSource,       // the smoke grid's single emitter; object stays null
    };

    const char* EditorObjectKindName(EditorObjectKind kind);

    // What the editor panels act on. `object` is only valid while ApplicationCore::GetSceneGeneration()
    // still equals `sceneGeneration` and the object is still listed by ApplicationCore.
    struct EditorSelection
    {
        EditorObjectKind kind = EditorObjectKind::None;
        SObject* object = nullptr;
        uint64_t sceneGeneration = 0;
        uint32_t revision = 0;  // bumped on every change, so panels can drop per-selection caches
        uint32_t index = 0;     // GIProbe: grid index (x fastest, as GI_ProbeLinearIndex); WindSource: source id

        void Select(EditorObjectKind newKind, SObject* newObject, uint64_t generation, uint32_t newIndex = 0)
        {
            kind = newKind;
            object = newObject;
            sceneGeneration = generation;
            index = newIndex;
            ++revision;
        }
        void Clear() { Select(EditorObjectKind::None, nullptr, 0); }
        bool IsEmpty() const { return kind == EditorObjectKind::None; }
    };
}

namespace SasamiEngine::inline Application { using namespace Editor; }
