// CPU twins of the reflection probe cube / box helpers (see ReflectionProbeMath.h).
// Face order and orientation follow CubemapTexelDirection in Shaders/Compute/Sky/AtmosphereCommon.hlsli.
#include "Renderer/GI/ReflectionProbeMath.h"

#include "Foundation/Math/MathUtil.h"
#include "Foundation/Math/ViewProjection.h"

#include <algorithm>
#include <cmath>

namespace SasamiEngine::Render::ReflectionProbeMath
{
    namespace
    {
        constexpr float BOX_PROJECT_INFINITY = 1.0e30f;
        constexpr float BOX_PROJECT_TINY = 1.0e-20f;

        struct FaceAxes
        {
            float right[3];
            float up[3];
            float forward[3];
        };

        constexpr FaceAxes FACE_AXES[6] = {
            { { 0.0f, 0.0f, -1.0f }, { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f } },
            { { 0.0f, 0.0f, 1.0f }, { 0.0f, 1.0f, 0.0f }, { -1.0f, 0.0f, 0.0f } },
            { { 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, -1.0f }, { 0.0f, 1.0f, 0.0f } },
            { { 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, { 0.0f, -1.0f, 0.0f } },
            { { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f } },
            { { -1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, -1.0f } },
        };
    }

    void CubemapTexelDirection(uint32_t face, uint32_t x, uint32_t y, uint32_t faceSize, float outDir[3])
    {
        const float size = static_cast<float>(faceSize);
        const float s = ((static_cast<float>(x) + 0.5f) / size) * 2.0f - 1.0f;
        const float t = ((static_cast<float>(y) + 0.5f) / size) * 2.0f - 1.0f;

        float d[3] = { 0.0f, 0.0f, 0.0f };
        switch (face)
        {
        case 0: d[0] = 1.0f;  d[1] = -t;   d[2] = -s;   break;
        case 1: d[0] = -1.0f; d[1] = -t;   d[2] = s;    break;
        case 2: d[0] = s;     d[1] = 1.0f; d[2] = t;    break;
        case 3: d[0] = s;     d[1] = -1.0f; d[2] = -t;  break;
        case 4: d[0] = s;     d[1] = -t;   d[2] = 1.0f; break;
        default: d[0] = -s;   d[1] = -t;   d[2] = -1.0f; break;
        }

        const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        const float inv = len > 0.0f ? 1.0f / len : 0.0f;
        outDir[0] = d[0] * inv;
        outDir[1] = d[1] * inv;
        outDir[2] = d[2] * inv;
    }

    void CubeFaceBasis(uint32_t face, float outRight[3], float outUp[3], float outForward[3])
    {
        const FaceAxes& axes = FACE_AXES[face < 6 ? face : 5];
        for (int i = 0; i < 3; ++i)
        {
            outRight[i] = axes.right[i];
            outUp[i] = axes.up[i];
            outForward[i] = axes.forward[i];
        }
    }

    RenderCameraProxy BuildFaceCameraProxy(uint32_t face, const float position[3], float nearClip, float farClip)
    {
        RenderCameraProxy proxy;
        CubeFaceBasis(face, proxy.cameraRight, proxy.cameraUp, proxy.cameraForward);

        float view[16];
        float proj[16];
        Foundation::Math::BuildLookToView(position, proxy.cameraRight, proxy.cameraUp, proxy.cameraForward, view);
        Foundation::Math::BuildPerspectiveReverseZ(1.0f, 1.0f, nearClip, farClip, proj);
        Foundation::Math::Mul4x4(view, proj, proxy.viewProjection);
        for (int i = 0; i < 16; ++i)
        {
            proxy.projection[i] = proj[i];
        }

        proxy.cameraPosition[0] = position[0];
        proxy.cameraPosition[1] = position[1];
        proxy.cameraPosition[2] = position[2];
        proxy.nearClip = nearClip;
        proxy.farClip = farClip;
        proxy.tanHalfFovY = 1.0f;
        proxy.aspectRatio = 1.0f;
        proxy.cameraMode = RenderCameraMode::Pbr;
        return proxy;
    }

    void BoxProjectDirection(const float worldPos[3], const float r[3], const float boxMin[3], const float boxMax[3],
                             const float probePos[3], float outDir[3])
    {
        float furthest[3];
        for (int i = 0; i < 3; ++i)
        {
            if (std::fabs(r[i]) < BOX_PROJECT_TINY)
            {
                furthest[i] = BOX_PROJECT_INFINITY;
                continue;
            }
            const float firstPlane = (boxMax[i] - worldPos[i]) / r[i];
            const float secondPlane = (boxMin[i] - worldPos[i]) / r[i];
            furthest[i] = std::max(firstPlane, secondPlane);
        }

        const float hitT = std::min(std::min(furthest[0], furthest[1]), furthest[2]);
        for (int i = 0; i < 3; ++i)
        {
            outDir[i] = worldPos[i] + r[i] * hitT - probePos[i];
        }
    }

    float BoxFadeWeight(const float worldPos[3], const float boxMin[3], const float boxMax[3], float fade)
    {
        float nearestFace = BOX_PROJECT_INFINITY;
        for (int i = 0; i < 3; ++i)
        {
            if (worldPos[i] < boxMin[i] || worldPos[i] > boxMax[i])
            {
                return 0.0f;
            }
            nearestFace = std::min(nearestFace, std::min(worldPos[i] - boxMin[i], boxMax[i] - worldPos[i]));
        }

        if (fade > 0.0f)
        {
            return std::clamp(nearestFace / fade, 0.0f, 1.0f);
        }
        return 1.0f;
    }
}
