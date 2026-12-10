#include "Application/Editor/EditorSelection.h"

namespace SasamiEngine::inline Application::Editor
{
    const char* EditorObjectKindName(EditorObjectKind kind)
    {
        switch (kind)
        {
        case EditorObjectKind::StaticModel: return "static";
        case EditorObjectKind::SkinnedModel: return "skinned";
        case EditorObjectKind::PointLight: return "point";
        case EditorObjectKind::SpotLight: return "spot";
        case EditorObjectKind::Camera: return "camera";
        case EditorObjectKind::DirectionalLight: return "directional";
        case EditorObjectKind::GIProbe: return "probe";
        case EditorObjectKind::WindSource: return "wind";
        case EditorObjectKind::SmokeSource: return "smoke";
        default: return "none";
        }
    }
}
