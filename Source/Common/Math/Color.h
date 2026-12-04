#pragma once
#ifndef SASAMI_COMMON_MODULE_INTERFACE
#error This header belongs to the Sasami.Common module; write "import Sasami.Common;" instead.
#endif

namespace SasamiEngine::Common::Math
{
    struct Color
    {
        float r = 1.0f;
        float g = 1.0f;
        float b = 1.0f;
        float a = 1.0f;

        constexpr Color() = default;
        constexpr Color(float inR, float inG, float inB, float inA = 1.0f)
            : r(inR), g(inG), b(inB), a(inA)
        {
        }

        constexpr float* Data() { return &r; }
        constexpr const float* Data() const { return &r; }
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
