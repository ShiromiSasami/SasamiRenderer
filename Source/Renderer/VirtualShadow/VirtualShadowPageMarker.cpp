#include "Renderer/VirtualShadow/VirtualShadowPageMarker.h"

#include "Renderer/VirtualShadow/VirtualShadowClipmap.h"
#include "Renderer/VirtualShadow/VirtualShadowPageTable.h"

#include <algorithm>
#include <cmath>

namespace SasamiEngine::inline Renderer::VirtualShadow
{
    bool ReconstructMarkingPixel(const PageMarkingInput& input, float invWidth, float invHeight,
                                 uint32_t x, uint32_t y, float outWorld[3], float& outDistanceSq)
    {
        const float depth = input.depth[static_cast<size_t>(y) * input.width + x];
        if (depth <= 0.0f) {
            return false;
        }
        const float fx = static_cast<float>(x) + 0.5f;
        const float fy = static_cast<float>(y) + 0.5f;
        const float ndc[3] = { fx * invWidth * 2.0f - 1.0f, 1.0f - fy * invHeight * 2.0f, depth };
        float h[4] = {};
        TransformPoint(input.invViewProjection, ndc, h);
        if (std::fabs(h[3]) < 1e-20f) {
            return false;
        }
        outWorld[0] = h[0] / h[3];
        outWorld[1] = h[1] / h[3];
        outWorld[2] = h[2] / h[3];
        const float dx = outWorld[0] - input.cameraPos[0];
        const float dy = outWorld[1] - input.cameraPos[1];
        const float dz = outWorld[2] - input.cameraPos[2];
        outDistanceSq = dx * dx + dy * dy + dz * dz;
        return true;
    }

    PageMarkingStats MarkVisiblePages(const PageMarkingInput& input, const VirtualShadowClipmap& clipmap,
                                      VirtualShadowPageTable& table)
    {
        PageMarkingStats stats{};
        if (!input.depth || !input.invViewProjection || !input.cameraPos || input.width == 0 || input.height == 0) {
            return stats;
        }
        const float invWidth = 1.0f / static_cast<float>(input.width);
        const float invHeight = 1.0f / static_cast<float>(input.height);
        const float filter = static_cast<float>(clipmap.Settings().filterTexels);
        for (uint32_t y = 0; y < input.height; ++y) {
            for (uint32_t x = 0; x < input.width; ++x) {
                if (input.depth[static_cast<size_t>(y) * input.width + x] <= 0.0f) {
                    continue;
                }
                ++stats.geometryPixels;
                float world[3] = {};
                float distanceSq = 0.0f;
                if (!ReconstructMarkingPixel(input, invWidth, invHeight, x, y, world, distanceSq)) {
                    ++stats.outOfRangePixels;
                    continue;
                }
                const int level = clipmap.SelectLevelFromSquaredDistance(distanceSq);
                const VirtualTexel texel = clipmap.Project(level, world);
                if (level < 0 || !texel.valid) {
                    ++stats.outOfRangePixels;
                    continue;
                }
                const float maxTexel = static_cast<float>(VIRTUAL_SIZE - 1);
                const uint32_t x0 = static_cast<uint32_t>((std::max)(texel.x - filter, 0.0f)) / PAGE_SIZE;
                const uint32_t x1 = static_cast<uint32_t>((std::min)(texel.x + filter, maxTexel)) / PAGE_SIZE;
                const uint32_t y0 = static_cast<uint32_t>((std::max)(texel.y - filter, 0.0f)) / PAGE_SIZE;
                const uint32_t y1 = static_cast<uint32_t>((std::min)(texel.y + filter, maxTexel)) / PAGE_SIZE;
                for (uint32_t py = y0; py <= y1; ++py) {
                    for (uint32_t px = x0; px <= x1; ++px) {
                        table.Request(level, px, py);
                    }
                }
            }
        }
        return stats;
    }
}
