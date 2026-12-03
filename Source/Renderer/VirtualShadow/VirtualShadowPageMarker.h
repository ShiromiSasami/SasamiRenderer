#pragma once

#include <cstdint>

namespace SasamiEngine::Renderer::VirtualShadow
{
    class VirtualShadowClipmap;
    class VirtualShadowPageTable;

    // CPU reference of page marking (GPU twin: GpuVirtualShadowPageBuilder): every pixel with geometry
    // (reverse-Z depth > 0) is reconstructed to world space, picks its clipmap level by camera
    // distance and requests the page under its shadow texel, plus the pages the lookup filter
    // reaches (filterTexels around it).
    struct PageMarkingInput
    {
        const float* depth = nullptr;       // width * height reverse-Z depths, row 0 = top
        uint32_t width = 0;
        uint32_t height = 0;
        const float* invViewProjection = nullptr;  // camera clip -> world, row vectors
        const float* cameraPos = nullptr;
    };

    struct PageMarkingStats
    {
        uint32_t geometryPixels = 0;
        uint32_t outOfRangePixels = 0;      // beyond the last level or outside its depth range
    };

    // World position and squared camera distance of pixel (x, y); false for sky (depth <= 0) or a
    // degenerate w. Every float op is spelled out in the order VirtualShadowPages_CS.hlsl uses,
    // so both sides land on the same page. invWidth / invHeight = 1 / width, 1 / height.
    bool ReconstructMarkingPixel(const PageMarkingInput& input, float invWidth, float invHeight,
                                 uint32_t x, uint32_t y, float outWorld[3], float& outDistanceSq);

    PageMarkingStats MarkVisiblePages(const PageMarkingInput& input, const VirtualShadowClipmap& clipmap,
                                      VirtualShadowPageTable& table);
}

namespace SasamiEngine { using namespace Renderer; }
