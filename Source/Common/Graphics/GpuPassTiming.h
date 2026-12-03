#pragma once

#include <string>

namespace SasamiEngine::Common::Graphics
{
    struct GpuPassTiming
    {
        std::string name;
        double milliseconds = 0.0;
    };
}
