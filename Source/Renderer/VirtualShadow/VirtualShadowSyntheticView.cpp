#include "Renderer/VirtualShadow/VirtualShadowSyntheticView.h"

#include "Renderer/VirtualShadow/VirtualShadowClipmap.h"

#include "Foundation/Math/MathUtil.h"
#include "Foundation/Math/ViewProjection.h"

#include <cmath>

namespace SasamiEngine::Render::VirtualShadow
{
    SyntheticGroundView::SyntheticGroundView(uint32_t w, uint32_t h)
        : width(w), height(h)
    {
        const float pitch = 20.0f * 3.14159265f / 180.0f;
        const float forward[3] = { 0.0f, -std::sin(pitch), std::cos(pitch) };
        const float worldUp[3] = { 0.0f, 1.0f, 0.0f };
        float right[3] = {};
        float up[3] = {};
        Foundation::Math::Cross(worldUp, forward, right);
        Foundation::Math::Normalize(right);
        Foundation::Math::Cross(forward, right, up);
        float view[16] = {};
        float proj[16] = {};
        const float fovY = 60.0f * 3.14159265f / 180.0f;
        Foundation::Math::BuildLookToView(cameraPos, right, up, forward, view);
        Foundation::Math::BuildPerspectiveReverseZFov(fovY, static_cast<float>(width) / static_cast<float>(height),
                                                      0.1f, 20000.0f, proj);
        for (int r = 0; r < 4; ++r) {
            for (int c = 0; c < 4; ++c) {
                float sum = 0.0f;
                for (int k = 0; k < 4; ++k) {
                    sum += view[r * 4 + k] * proj[k * 4 + c];
                }
                viewProjection[r * 4 + c] = sum;
            }
        }
        InvertMatrix4(viewProjection, invViewProjection);
        pixelAngle = 2.0f * std::tan(fovY * 0.5f) / static_cast<float>(height);
        depth.assign(static_cast<size_t>(width) * height, 0.0f);
        for (uint32_t y = 0; y < height; ++y) {
            for (uint32_t x = 0; x < width; ++x) {
                // Ray through the pixel centre, intersected with y = 0 (sky stays 0).
                const float ndcNear[3] = { (x + 0.5f) / width * 2.0f - 1.0f, 1.0f - (y + 0.5f) / height * 2.0f, 1.0f };
                float hNear[4] = {};
                TransformPoint(invViewProjection, ndcNear, hNear);
                const float p[3] = { hNear[0] / hNear[3], hNear[1] / hNear[3], hNear[2] / hNear[3] };
                const float dir[3] = { p[0] - cameraPos[0], p[1] - cameraPos[1], p[2] - cameraPos[2] };
                if (dir[1] >= -1e-6f) {
                    continue;
                }
                const float t = -cameraPos[1] / dir[1];
                const float hit[3] = { cameraPos[0] + dir[0] * t, 0.0f, cameraPos[2] + dir[2] * t };
                float clip[4] = {};
                TransformPoint(viewProjection, hit, clip);
                const float z = clip[2] / clip[3];
                if (z > 0.0f && z <= 1.0f) {
                    depth[static_cast<size_t>(y) * width + x] = z;
                }
            }
        }
    }
}
