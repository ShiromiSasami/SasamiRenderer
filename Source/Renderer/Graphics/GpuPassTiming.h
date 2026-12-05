#pragma once

#include <string>

namespace SasamiEngine::Renderer::Graphics
{
    struct GpuPassTiming
    {
        std::string name;
        double milliseconds = 0.0;
    };
}
