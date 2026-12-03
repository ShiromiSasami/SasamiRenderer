#pragma once

#include "Application/Component/IComponent.h"
#include "Common/Math/Rotation3.h"
#include "Common/Math/Vector3.h"

namespace SasamiEngine::Application
{
    struct TransformComponent : public IComponent
    {
        Vector3 position = Vector3(0.0f, 0.0f, 0.0f);
        Rotation3 rotation = Rotation3(0.0f, 0.0f, 0.0f); // pitch, yaw, roll
        Vector3 scale = Vector3(1.0f, 1.0f, 1.0f);
    };
}
namespace SasamiEngine { using namespace Application; }
