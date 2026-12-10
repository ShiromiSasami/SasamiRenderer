#pragma once
#include "Gameplay/XpbdSolver.h"

#include <algorithm>
#include <functional>
#include <string>
#include <vector>

// Rigid body correction helpers shared by XpbdSolver.cpp and XpbdSolverConvex.cpp only.
namespace SasamiEngine::inline Application::Gameplay::XpbdDetail
{
    using namespace Renderer::Anim;

    // Dynamic and awake: sleeping bodies are solved as static.
    inline bool Moves(const XpbdBody* b) { return b && b->invMass > 0.0f && !b->asleep; }

    // R (I^-1 (R^T v)) for a world vector v; 0 for the world / static / sleeping bodies.
    inline Vec3 InvInertiaWorld(const XpbdBody* b, const Vec3& v)
    {
        if (!Moves(b))
            return {};
        const Vec3 local = QuatRotate(QuatConjugate(b->rotation), v);
        return QuatRotate(b->rotation, MulComponents(local, b->invInertia));
    }

    // q += 0.5 [w, 0] q (paper eq. 8 / 9 and the sub-step integration), normalized.
    inline void RotateBody(XpbdBody& b, const Vec3& w)
    {
        const Quat dq = QuatMul({ w.x, w.y, w.z, 0.0f }, b.rotation);
        b.rotation = QuatNormalize({ b.rotation.x + 0.5f * dq.x, b.rotation.y + 0.5f * dq.y,
                                     b.rotation.z + 0.5f * dq.z, b.rotation.w + 0.5f * dq.w });
    }

    inline float PositionalW(const XpbdBody* b, const Vec3& r, const Vec3& n)
    {
        if (!Moves(b))
            return 0.0f;
        const Vec3 rn = Cross(r, n);
        return b->invMass + Dot(rn, InvInertiaWorld(b, rn));
    }

    // Removes `error` = (point on b0) - (point on b1), r0 / r1 = the points minus the body
    // centers, null = world (paper eq. 2-9).
    inline void ApplyPositional(XpbdBody* b0, XpbdBody* b1, const Vec3& r0, const Vec3& r1, const Vec3& error,
                                float alpha, float& lambda)
    {
        const float c = Length(error);
        if (c < 1e-9f)
            return;
        const Vec3 n = error * (1.0f / c);
        const float w = PositionalW(b0, r0, n) + PositionalW(b1, r1, n);
        if (w + alpha <= 0.0f)
            return;
        const float dl = (-c - alpha * lambda) / (w + alpha);
        lambda += dl;
        const Vec3 p = n * dl;
        if (Moves(b0))
        {
            b0->position += p * b0->invMass;
            RotateBody(*b0, InvInertiaWorld(b0, Cross(r0, p)));
        }
        if (Moves(b1))
        {
            b1->position -= p * b1->invMass;
            RotateBody(*b1, -InvInertiaWorld(b1, Cross(r1, p)));
        }
    }

    inline Vec3 ClosestPointSegment(const Vec3& p, const Vec3& a, const Vec3& b)
    {
        const Vec3 ab = b - a;
        const float len2 = LengthSq(ab);
        return len2 < 1e-12f ? a : a + ab * std::clamp(Dot(p - a, ab) / len2, 0.0f, 1.0f);
    }

    inline XpbdBody* BodyOf(std::vector<XpbdBody>& bodies, uint32_t id)
    {
        return id == XPBD_WORLD ? nullptr : &bodies[id];
    }

    // An awake dynamic body wakes its sleeping joint partners, along the whole chain (one pass per
    // link against the joint order, so up to joints^2 checks for a long reversed chain).
    inline void WakeJointPartners(std::vector<XpbdBody>& bodies, const std::vector<XpbdJoint>& joints)
    {
        for (bool woke = true; woke;)
        {
            woke = false;
            for (const XpbdJoint& j : joints)
            {
                XpbdBody* b0 = BodyOf(bodies, j.body0);
                XpbdBody* b1 = BodyOf(bodies, j.body1);
                if (!b0 || !b1 || b0->asleep == b1->asleep || b0->invMass <= 0.0f || b1->invMass <= 0.0f)
                    continue;
                b0->asleep = b1->asleep = false;
                b0->stillTime = b1->stillTime = 0.0f;
                woke = true;
            }
        }
    }
}

namespace SasamiEngine::inline Application::Gameplay
{
    // Convex hull checks of RunXpbdSelfTest (box on the ground, stack, on a static box, broad phase).
    void RunXpbdConvexSelfTest(const std::function<void(const std::string&, bool, const std::string&)>& check);
}
