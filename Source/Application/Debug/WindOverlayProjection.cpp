#include "Application/Debug/WindOverlayProjection.h"

#include "Renderer/Voxel/SdfSphereTracer.h"
#include "Common/Math/MathUtil.h"
#include "Common/Math/ViewProjection.h"

#include <cmath>

namespace SasamiEngine::Application::Debug
{
    namespace
    {
        constexpr float MIN_VIEW_DEPTH = 0.05f;
        constexpr float CAMERA_CLEARANCE = 2.0f;  // voxels

        using Common::Math::Dot3;
    }

    bool ProjectToOverlay(const Renderer::RenderCameraProxy& camera, const ImVec2& origin, const ImVec2& size,
                          const float point[3], ImVec2& out, float* outDepth)
    {
        const float rel[3] = { point[0] - camera.cameraPosition[0], point[1] - camera.cameraPosition[1],
                               point[2] - camera.cameraPosition[2] };
        const float z = Dot3(rel, camera.cameraForward);
        if (z < MIN_VIEW_DEPTH) {
            return false;
        }
        float sx = 0.0f;
        float sy = 0.0f;
        Common::Math::PerspectiveViewToNdc(camera.projection, Dot3(rel, camera.cameraRight),
                                               Dot3(rel, camera.cameraUp), z, sx, sy);
        out.x = origin.x + (sx + 1.0f) * 0.5f * size.x;
        out.y = origin.y + (1.0f - sy) * 0.5f * size.y;
        if (outDepth) {
            *outDepth = z;
        }
        return std::isfinite(out.x) && std::isfinite(out.y);
    }

    void OverlayPixelRay(const Renderer::RenderCameraProxy& camera, const ImVec2& size, float pixelX, float pixelY,
                         float outDirection[3])
    {
        const float sx = 2.0f * pixelX / size.x - 1.0f;
        const float sy = 1.0f - 2.0f * pixelY / size.y;
        float rayView[3];
        Common::Math::PerspectiveViewRay(camera.projection, sx, sy, rayView);
        for (int i = 0; i < 3; ++i) {
            outDirection[i] = rayView[2] * camera.cameraForward[i] + rayView[0] * camera.cameraRight[i] +
                              rayView[1] * camera.cameraUp[i];
        }
        const float len = std::sqrt(Dot3(outDirection, outDirection));
        for (int i = 0; i < 3; ++i) {
            outDirection[i] /= len;
        }
    }

    float OverlayPixelsPerUnit(const Renderer::RenderCameraProxy& camera, const ImVec2& size, float depth)
    {
        // proj[5] = 1 / tan(half fov y): NDC y per view unit at depth 1.
        return 0.5f * size.y * camera.projection[5] / (depth > MIN_VIEW_DEPTH ? depth : MIN_VIEW_DEPTH);
    }

    bool IsOccludedBySdf(const Renderer::Voxel::SignedDistanceGrid& field, const Renderer::Voxel::VoxelGridDesc& desc,
                         const float cameraPosition[3], const float point[3])
    {
        const float dir[3] = { cameraPosition[0] - point[0], cameraPosition[1] - point[1], cameraPosition[2] - point[2] };
        const float dist = std::sqrt(Dot3(dir, dir));
        const Renderer::Voxel::SdfTraceSettings settings;
        const Renderer::Voxel::SdfRayHit hit = Renderer::Voxel::TraceSdfRay(field, desc, point, dir, settings);
        return hit.hit && hit.t < dist - CAMERA_CLEARANCE * desc.voxelSize;
    }
}
