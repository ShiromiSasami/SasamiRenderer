#pragma once
#ifndef SASAMI_COMMON_MODULE_INTERFACE
#error This header belongs to the Sasami.Common module; write "import Sasami.Common;" instead.
#endif

#include <cmath>

// The one place view and projection matrices are built (cameras, every shadow caster, the editor).
//
// Convention, shared by every backend (see README "coordinate conventions"):
//   - row vectors, row-major float[16]: p' = p * M, translation in m[12..14], composed left to right
//     (world * view * proj);
//   - left-handed view space: +x right, +y up, +z forward (into the screen);
//   - reverse-Z: NDC depth 1 at the near plane, 0 at the far plane (GreaterEqual test, clear to 0);
//   - NDC +y up. Vulkan flips y in the viewport, OpenGL reads the same bytes column-major.
// Same layout as DirectXMath's XMMatrixLookToLH / XMMatrixPerspectiveFovLH (with near and far swapped)
// and XMMatrixOrthographicOffCenterLH (likewise). The basis is passed in; every caller builds it
// left-handed (right = up x forward), so front faces stay clockwise on screen in every view.
namespace SasamiEngine::Common::Math
{
    // World -> view for an eye at `eye` whose view axes are right / up / forward (unit, world space).
    // x' = dot(p - eye, right), y' = dot(p - eye, up), z' = dot(p - eye, forward).
    inline void BuildLookToView(const float eye[3], const float right[3], const float up[3], const float forward[3],
                                float out[16])
    {
        out[0] = right[0]; out[1] = up[0]; out[2] = forward[0]; out[3] = 0.0f;
        out[4] = right[1]; out[5] = up[1]; out[6] = forward[1]; out[7] = 0.0f;
        out[8] = right[2]; out[9] = up[2]; out[10] = forward[2]; out[11] = 0.0f;
        out[12] = -(eye[0] * right[0] + eye[1] * right[1] + eye[2] * right[2]);
        out[13] = -(eye[0] * up[0] + eye[1] * up[1] + eye[2] * up[2]);
        out[14] = -(eye[0] * forward[0] + eye[1] * forward[1] + eye[2] * forward[2]);
        out[15] = 1.0f;
    }

    // Perspective, reverse-Z: x_ndc = xScale x / z, y_ndc = yScale y / z, z_ndc = n (f - z) / (z (f - n)),
    // so z = n -> 1 and z = f -> 0; w = z.
    inline void BuildPerspectiveReverseZ(float xScale, float yScale, float nearZ, float farZ, float out[16])
    {
        out[0] = xScale; out[1] = 0.0f;   out[2] = 0.0f;                                   out[3] = 0.0f;
        out[4] = 0.0f;   out[5] = yScale; out[6] = 0.0f;                                   out[7] = 0.0f;
        out[8] = 0.0f;   out[9] = 0.0f;   out[10] = nearZ / (nearZ - farZ);                out[11] = 1.0f;
        out[12] = 0.0f;  out[13] = 0.0f;  out[14] = (farZ * nearZ) / (farZ - nearZ);      out[15] = 0.0f;
    }

    // Same, from the full vertical field of view (rad) and width / height.
    inline void BuildPerspectiveReverseZFov(float fovY, float aspect, float nearZ, float farZ, float out[16])
    {
        const float yScale = 1.0f / std::tan(fovY * 0.5f);
        BuildPerspectiveReverseZ(yScale / aspect, yScale, nearZ, farZ, out);
    }

    // Half extents of the view frustum at view depth 1 (tan of the half field of view per axis), read
    // back from a BuildPerspectiveReverseZ[Fov] matrix: 1 / xScale and 1 / yScale.
    inline void PerspectiveTanHalfFov(const float proj[16], float& tanHalfFovX, float& tanHalfFovY)
    {
        tanHalfFovX = 1.0f / proj[0];
        tanHalfFovY = 1.0f / proj[5];
    }

    // View-space direction (not normalized, z = 1) through NDC (ndcX, ndcY) of a perspective matrix built
    // here. Inverse of x_ndc = proj[0] x / z + proj[8], y_ndc = proj[5] y / z + proj[9] (the off-centre
    // terms are 0 for the symmetric frustum, kept so the inverse stays exact if they are not).
    inline void PerspectiveViewRay(const float proj[16], float ndcX, float ndcY, float outView[3])
    {
        outView[0] = (ndcX - proj[8]) / proj[0];
        outView[1] = (ndcY - proj[9]) / proj[5];
        outView[2] = 1.0f;
    }

    // NDC (x, y) of a view-space point at depth viewZ (> 0) for a perspective matrix built here:
    // x_ndc = proj[0] x / z + proj[8], y_ndc = proj[5] y / z + proj[9]. Inverse of PerspectiveViewRay.
    inline void PerspectiveViewToNdc(const float proj[16], float viewX, float viewY, float viewZ, float& ndcX,
                                     float& ndcY)
    {
        ndcX = proj[0] * viewX / viewZ + proj[8];
        ndcY = proj[5] * viewY / viewZ + proj[9];
    }

    // The same perspective with forward-Z depth terms (near -> 0, far -> 1); x, y and w are unchanged.
    // Only for libraries that assume forward-Z clip space (ImGuizmo culls clip z < 0.001 as "behind").
    inline void PerspectiveReverseZToForwardZ(const float in[16], float nearZ, float farZ, float out[16])
    {
        for (int i = 0; i < 16; ++i)
        {
            out[i] = in[i];
        }
        out[10] = farZ / (farZ - nearZ);
        out[14] = -nearZ * farZ / (farZ - nearZ);
    }

    // Orthographic, reverse-Z: [l, r] x [b, t] -> [-1, 1]^2, z_ndc = (f - z) / (f - n), so n -> 1 and f -> 0.
    inline void BuildOrthoReverseZ(float l, float r, float b, float t, float nearZ, float farZ, float out[16])
    {
        out[0] = 2.0f / (r - l);     out[1] = 0.0f;               out[2] = 0.0f;                    out[3] = 0.0f;
        out[4] = 0.0f;               out[5] = 2.0f / (t - b);     out[6] = 0.0f;                    out[7] = 0.0f;
        out[8] = 0.0f;               out[9] = 0.0f;               out[10] = -1.0f / (farZ - nearZ); out[11] = 0.0f;
        out[12] = -(r + l) / (r - l);
        out[13] = -(t + b) / (t - b);
        out[14] = farZ / (farZ - nearZ);
        out[15] = 1.0f;
    }
}

namespace SasamiEngine { using namespace Common; }
