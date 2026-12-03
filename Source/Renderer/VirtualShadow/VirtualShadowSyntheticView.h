#pragma once

#include <cstdint>
#include <vector>

namespace SasamiEngine::Renderer::VirtualShadow
{
    // Test input shared by the CPU self test and the GPU page check: a camera 20 m above the
    // ground plane y = 0, looking down 20 degrees toward +z (60 deg vertical FOV, reverse-Z),
    // with the ground's reverse-Z depth per pixel (sky = 0).
    struct SyntheticGroundView
    {
        SyntheticGroundView(uint32_t width, uint32_t height);

        uint32_t width = 0;
        uint32_t height = 0;
        float cameraPos[3] = { 3.0f, 20.0f, -5.0f };
        float viewProjection[16] = {};
        float invViewProjection[16] = {};
        float pixelAngle = 0.0f;    // 2 tan(fovY / 2) / height
        std::vector<float> depth;   // width * height, row 0 = top
    };
}

namespace SasamiEngine { using namespace Renderer; }
