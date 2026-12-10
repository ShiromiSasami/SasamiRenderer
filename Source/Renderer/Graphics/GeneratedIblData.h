#pragma once

#include <cstdint>
#include <vector>

namespace SasamiEngine::inline Renderer::Graphics
{
    struct GeneratedIblData
    {
        std::vector<std::vector<float>> irradianceFaces;
        std::vector<std::vector<float>> prefilterSubresources;
        std::vector<float> brdfLutPixels;
        float diffuseShCoefficients[9][3] = {};
        uint32_t prefilterMipLevels = 0;
    };
}
