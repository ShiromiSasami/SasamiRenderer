#include "Common/Math/ViewProjectionSelfTest.h"

#include <cmath>
#include <cstring>

#include "Common/Math/MathUtil.h"
#include "Common/Math/ViewProjection.h"

namespace SasamiEngine::Common::Math
{
    namespace
    {
        // The formulas as they were written by hand before ViewProjection.h (Camera.cpp, MathUtil.h spot /
        // cube / directional, LightSystemShadow.cpp CSM). Only used to prove the shared builders are identical.
        void ReferenceView(const float p[3], const float r[3], const float u[3], const float f[3], float out[16])
        {
            const float view[16] = {
                r[0], u[0], f[0], 0.0f,
                r[1], u[1], f[1], 0.0f,
                r[2], u[2], f[2], 0.0f,
                -(p[0] * r[0] + p[1] * r[1] + p[2] * r[2]),
                -(p[0] * u[0] + p[1] * u[1] + p[2] * u[2]),
                -(p[0] * f[0] + p[1] * f[1] + p[2] * f[2]),
                1.0f,
            };
            std::memcpy(out, view, sizeof(view));
        }

        void ReferencePerspective(float aspect, float fov, float zn, float zf, float out[16])
        {
            const float yScale = 1.0f / std::tan(fov * 0.5f);
            const float xScale = yScale / aspect;
            const float proj[16] = {
                xScale, 0, 0, 0,
                0, yScale, 0, 0,
                0, 0, zn / (zn - zf), 1,
                0, 0, (zf * zn) / (zf - zn), 0,
            };
            std::memcpy(out, proj, sizeof(proj));
        }

        void ReferenceOrtho(float l, float r, float b, float t, float n, float f, float out[16])
        {
            const float proj[16] = {
                2 / (r - l), 0, 0, 0,
                0, 2 / (t - b), 0, 0,
                0, 0, -1 / (f - n), 0,
                -(r + l) / (r - l), -(t + b) / (t - b), f / (f - n), 1,
            };
            std::memcpy(out, proj, sizeof(proj));
        }

        float DepthOf(const float m[16], float x, float y, float z)
        {
            const float clipZ = x * m[2] + y * m[6] + z * m[10] + m[14];
            const float clipW = x * m[3] + y * m[7] + z * m[11] + m[15];
            return clipZ / clipW;
        }
    }

    int RunViewProjectionSelfTest(std::string& failed)
    {
        int passed = 0;
        const auto check = [&](bool ok, const char* name) {
            if (ok) {
                ++passed;
            } else {
                failed += failed.empty() ? name : std::string(",") + name;
            }
        };
        const auto same = [](const float a[16], const float b[16]) { return std::memcmp(a, b, 16 * sizeof(float)) == 0; };

        // View: an arbitrary orthonormal basis and an eye away from the origin.
        float f[3] = { 0.3f, -0.4f, 0.866f };
        Normalize(f);
        const float worldUp[3] = { 0.0f, 1.0f, 0.0f };
        float r[3];
        Cross(worldUp, f, r);
        Normalize(r);
        float u[3];
        Cross(f, r, u);
        Normalize(u);
        const float eye[3] = { 12.5f, -3.25f, 101.75f };
        float a[16];
        float b[16];
        BuildLookToView(eye, r, u, f, a);
        ReferenceView(eye, r, u, f, b);
        check(same(a, b), "viewBits");
        float origin[3];
        TransformPoint(a, eye, origin);
        check(std::fabs(origin[0]) < 1e-4f && std::fabs(origin[1]) < 1e-4f && std::fabs(origin[2]) < 1e-4f, "eyeAtOrigin");

        // Perspective: camera-style (aspect, fov) and the square spot / cube frusta.
        const float zn = 0.05f;
        const float zf = 500.0f;
        BuildPerspectiveReverseZFov(Deg(60.0f), 1264.0f / 681.0f, zn, zf, a);
        ReferencePerspective(1264.0f / 681.0f, Deg(60.0f), zn, zf, b);
        check(same(a, b), "perspectiveBits");
        check(std::fabs(DepthOf(a, 0, 0, zn) - 1.0f) < 1e-5f, "perspectiveNear1");
        check(std::fabs(DepthOf(a, 0, 0, zf)) < 1e-5f, "perspectiveFar0");

        // Helpers that read the perspective back: tan per axis, the view ray through an NDC point
        // (projects back onto that point), and the forward-Z copy for ImGuizmo (near 0, far 1).
        float tanX = 0.0f;
        float tanY = 0.0f;
        PerspectiveTanHalfFov(a, tanX, tanY);
        const float tan30 = std::tan(Deg(30.0f));
        check(std::fabs(tanY - tan30) < 1e-6f && std::fabs(tanX - tan30 * (1264.0f / 681.0f)) < 1e-5f, "tanHalfFov");
        float ray[3];
        PerspectiveViewRay(a, 0.75f, -0.4f, ray);
        const float depth = 7.5f;
        const float p[3] = { ray[0] * depth, ray[1] * depth, ray[2] * depth };
        const float clipX = p[0] * a[0] + p[1] * a[4] + p[2] * a[8] + a[12];
        const float clipY = p[0] * a[1] + p[1] * a[5] + p[2] * a[9] + a[13];
        const float clipW = p[0] * a[3] + p[1] * a[7] + p[2] * a[11] + a[15];
        check(std::fabs(clipX / clipW - 0.75f) < 1e-6f && std::fabs(clipY / clipW + 0.4f) < 1e-6f, "viewRayRoundTrip");
        float ndcX = 0.0f;
        float ndcY = 0.0f;
        PerspectiveViewToNdc(a, p[0], p[1], p[2], ndcX, ndcY);
        check(std::fabs(ndcX - clipX / clipW) < 1e-6f && std::fabs(ndcY - clipY / clipW) < 1e-6f, "viewToNdc");
        // Same round trip on an off-centre frustum (proj[8], proj[9] != 0).
        {
            float off[16];
            std::memcpy(off, a, sizeof(off));
            off[8] = 0.1f;
            off[9] = -0.05f;
            float offRay[3];
            PerspectiveViewRay(off, 0.75f, -0.4f, offRay);
            const float q[3] = { offRay[0] * depth, offRay[1] * depth, offRay[2] * depth };
            const float qx = q[0] * off[0] + q[1] * off[4] + q[2] * off[8] + off[12];
            const float qy = q[0] * off[1] + q[1] * off[5] + q[2] * off[9] + off[13];
            const float qw = q[0] * off[3] + q[1] * off[7] + q[2] * off[11] + off[15];
            float offNdcX = 0.0f;
            float offNdcY = 0.0f;
            PerspectiveViewToNdc(off, q[0], q[1], q[2], offNdcX, offNdcY);
            check(std::fabs(qx / qw - 0.75f) < 1e-6f && std::fabs(qy / qw + 0.4f) < 1e-6f
                      && std::fabs(offNdcX - 0.75f) < 1e-6f && std::fabs(offNdcY + 0.4f) < 1e-6f,
                  "offCentreRoundTrip");
        }
        PerspectiveReverseZToForwardZ(a, zn, zf, b);
        check(std::fabs(DepthOf(b, 0, 0, zn)) < 1e-5f && std::fabs(DepthOf(b, 0, 0, zf) - 1.0f) < 1e-5f
                  && b[0] == a[0] && b[5] == a[5] && b[11] == a[11] && b[15] == a[15],
              "forwardZ");

        BuildPerspectiveReverseZ(1.0f, 1.0f, 0.1f, 25.0f, a);
        ReferencePerspective(1.0f, 2.0f * std::atan(1.0f), 0.1f, 25.0f, b);
        check(a[10] == b[10] && a[14] == b[14] && a[11] == 1.0f && a[15] == 0.0f, "squareDepthBits");

        // Orthographic: symmetric (directional fallback) and off-centre (CSM).
        BuildOrthoReverseZ(-14.0f, 14.0f, -14.0f, 14.0f, 30.0f, 60.0f, a);
        ReferenceOrtho(-14.0f, 14.0f, -14.0f, 14.0f, 30.0f, 60.0f, b);
        check(same(a, b), "orthoBits");
        BuildOrthoReverseZ(-3.5f, 7.25f, -2.0f, 9.5f, 0.001f, 180.0f, a);
        ReferenceOrtho(-3.5f, 7.25f, -2.0f, 9.5f, 0.001f, 180.0f, b);
        check(same(a, b), "orthoOffCentreBits");
        check(std::fabs(DepthOf(a, 0, 0, 0.001f) - 1.0f) < 1e-5f && std::fabs(DepthOf(a, 0, 0, 180.0f)) < 1e-5f,
              "orthoNear1Far0");
        return passed;
    }
}
