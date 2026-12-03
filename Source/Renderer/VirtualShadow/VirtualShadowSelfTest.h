#pragma once

#include <string>

namespace SasamiEngine::Renderer::VirtualShadow
{
    // CPU checks of the clipmap, page table and page marker (`render.vsm selftest`).
    std::string RunVirtualShadowSelfTest();
    // Level table for a light/camera pair (`render.vsm layout`).
    std::string DescribeVirtualShadowLayout(const float lightForward[3], const float cameraPos[3], float pixelAngle);
}

namespace SasamiEngine { using namespace Renderer; }
