#pragma once
#ifndef SASAMI_COMMON_MODULE_INTERFACE
#error This header belongs to the Sasami.Common module; write "import Sasami.Common;" instead.
#endif

namespace SasamiEngine::Common::Math
{
    struct Rotation3
    {
        float pitch = 0.0f;
        float yaw = 0.0f;
        float roll = 0.0f;

        constexpr Rotation3() = default;
        constexpr Rotation3(float inPitch, float inYaw, float inRoll)
            : pitch(inPitch), yaw(inYaw), roll(inRoll)
        {
        }

    };
}

// Lets the other layers name Common types unqualified. The directive sits on SasamiEngine rather
// than on a layer, so anything nested under it -- SasamiEngine::Renderer, SasamiEngine::Application -- finds these
// names by enclosing-namespace lookup.
//
// The SasamiRenderer -> SasamiEngine::<layer> namespace migration it was written for is finished; what
// is left is deciding whether the layers should qualify Common:: explicitly instead. That is not a
// mechanical change (roughly 76 files name these types unqualified), so the directive stays until then.
namespace SasamiEngine::Common { using namespace Math; }
namespace SasamiEngine { using namespace Common; }
