#pragma once

#include <string>

namespace SasamiEngine::inline Renderer::Graphics
{
    struct GpuPassTiming
    {
        std::string name;
        double milliseconds = 0.0;
    };
}
