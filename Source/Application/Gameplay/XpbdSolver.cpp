#include "Gameplay/XpbdSolver.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <sstream>

namespace SasamiEngine::Application::Gameplay
{
    using namespace Renderer::Anim;

    namespace
    {
        // Ericson 2005, Real-Time Collision Detection 5.1.5 (same as CapsuleCharacterController.cpp).
        Vec3 ClosestPointTriangle(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c)
        {
            const Vec3 ab = b - a;
            const Vec3 ac = c - a;
            const Vec3 ap = p - a;
            const float d1 = Dot(ab, ap);
            const float d2 = Dot(ac, ap);
            if (d1 <= 0.0f && d2 <= 0.0f) return a;
            const Vec3 bp = p - b;
            const float d3 = Dot(ab, bp);
            const float d4 = Dot(ac, bp);
            if (d3 >= 0.0f && d4 <= d3) return b;
            const float vc = d1 * d4 - d3 * d2;
            if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) return a + ab * (d1 / (d1 - d3));
            const Vec3 cp = p - c;
            const float d5 = Dot(ab, cp);
            const float d6 = Dot(ac, cp);
            if (d6 >= 0.0f && d5 <= d6) return c;
            const float vb = d5 * d2 - d1 * d6;
            if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) return a + ac * (d2 / (d2 - d6));
            const float va = d3 * d6 - d5 * d4;
            if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f)
                return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
            const float denom = 1.0f / (va + vb + vc);
            return a + ab * (vb * denom) + ac * (vc * denom);
        }

        Vec3 MinV(const Vec3& a, const Vec3& b) { return { std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z) }; }
        Vec3 MaxV(const Vec3& a, const Vec3& b) { return { std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z) }; }

        Vec3 ClosestPointSegment(const Vec3& p, const Vec3& a, const Vec3& b)
        {
            const Vec3 ab = b - a;
            const float len2 = LengthSq(ab);
            if (len2 < 1e-12f)
                return a;
            return a + ab * std::clamp(Dot(p - a, ab) / len2, 0.0f, 1.0f);
        }

        Vec3 AnyPerpendicular(const Vec3& v)
        {
            return Normalize(Cross(v, std::fabs(v.x) < 0.9f ? Vec3{ 1.0f, 0.0f, 0.0f } : Vec3{ 0.0f, 1.0f, 0.0f }));
        }

        void CapsuleSegment(const Vec3& position, const Quat& rotation, float halfHeight, Vec3& e0, Vec3& e1)
        {
            const Vec3 axis = QuatRotate(rotation, Vec3{ 0.0f, halfHeight, 0.0f });
            e0 = position - axis;
            e1 = position + axis;
        }

        // R (I^-1 (R^T v)) for a world vector v; 0 for the world / static bodies.
        Vec3 InvInertiaWorld(const XpbdBody* b, const Vec3& v)
        {
            if (!b || b->invMass <= 0.0f)
                return {};
            const Vec3 local = QuatRotate(QuatConjugate(b->rotation), v);
            return QuatRotate(b->rotation, MulComponents(local, b->invInertia));
        }

        // q += 0.5 [w, 0] q (paper eq. 8 / 9 and the sub-step integration), normalized.
        void RotateBody(XpbdBody& b, const Vec3& w)
        {
            const Quat dq = QuatMul({ w.x, w.y, w.z, 0.0f }, b.rotation);
            b.rotation = QuatNormalize({ b.rotation.x + 0.5f * dq.x, b.rotation.y + 0.5f * dq.y,
                                         b.rotation.z + 0.5f * dq.z, b.rotation.w + 0.5f * dq.w });
        }

        float PositionalW(const XpbdBody* b, const Vec3& r, const Vec3& n)
        {
            if (!b || b->invMass <= 0.0f)
                return 0.0f;
            const Vec3 rn = Cross(r, n);
            return b->invMass + Dot(rn, InvInertiaWorld(b, rn));
        }

        // Removes `error` = (point on b0) - (point on b1), r0 / r1 = the points minus the body
        // centers, null = world (paper eq. 2-9).
        void ApplyPositional(XpbdBody* b0, XpbdBody* b1, const Vec3& r0, const Vec3& r1, const Vec3& error,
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
            if (b0 && b0->invMass > 0.0f)
            {
                b0->position += p * b0->invMass;
                RotateBody(*b0, InvInertiaWorld(b0, Cross(r0, p)));
            }
            if (b1 && b1->invMass > 0.0f)
            {
                b1->position -= p * b1->invMass;
                RotateBody(*b1, -InvInertiaWorld(b1, Cross(r1, p)));
            }
        }

        // Removes the rotation `error` (axis * angle) of b0 relative to b1 (paper eq. 11-14).
        void ApplyAngular(XpbdBody* b0, XpbdBody* b1, const Vec3& error, float alpha, float& lambda)
        {
            const float theta = Length(error);
            if (theta < 1e-9f)
                return;
            const Vec3 n = error * (1.0f / theta);
            const float w = Dot(n, InvInertiaWorld(b0, n)) + Dot(n, InvInertiaWorld(b1, n));
            if (w + alpha <= 0.0f)
                return;
            const float dl = (-theta - alpha * lambda) / (w + alpha);
            lambda += dl;
            const Vec3 p = n * dl;
            if (b0 && b0->invMass > 0.0f)
                RotateBody(*b0, InvInertiaWorld(b0, p));
            if (b1 && b1->invMass > 0.0f)
                RotateBody(*b1, -InvInertiaWorld(b1, p));
        }

        struct JointPose
        {
            Vec3 p0, p1;        // attachment points
            Vec3 r0, r1;        // attachment points minus the body centers
            Vec3 axis0, axis1;
            Vec3 ref0, ref1;
        };

        JointPose PoseOf(const XpbdJoint& j, const std::vector<XpbdBody>& bodies)
        {
            JointPose pose;
            const auto side = [&](uint32_t id, const Vec3& anchor, const Vec3& axis, const Vec3& ref,
                                  Vec3& p, Vec3& r, Vec3& a, Vec3& f)
            {
                if (id == XPBD_WORLD)
                {
                    p = anchor;
                    r = {};
                    a = axis;
                    f = ref;
                    return;
                }
                const XpbdBody& b = bodies[id];
                r = QuatRotate(b.rotation, anchor);
                p = b.position + r;
                a = QuatRotate(b.rotation, axis);
                f = QuatRotate(b.rotation, ref);
            };
            side(j.body0, j.anchor0, j.axis0, j.ref0, pose.p0, pose.r0, pose.axis0, pose.ref0);
            side(j.body1, j.anchor1, j.axis1, j.ref1, pose.p1, pose.r1, pose.axis1, pose.ref1);
            return pose;
        }

        // Angle between the axes; outN = the axis that turns axis1 toward axis0.
        float SwingAngle(const JointPose& pose, Vec3& outN)
        {
            const Vec3 c = Cross(pose.axis1, pose.axis0);
            outN = Normalize(c, AnyPerpendicular(pose.axis1));
            return std::atan2(Length(c), Dot(pose.axis0, pose.axis1));
        }

        // Signed angle from ref1 to ref0 about outN = the mean axis (0 when the axes are opposite).
        float TwistAngle(const JointPose& pose, Vec3& outN)
        {
            outN = Normalize(pose.axis0 + pose.axis1);
            if (LengthSq(outN) == 0.0f)
                return 0.0f;
            const Vec3 f0 = Normalize(pose.ref0 - outN * Dot(pose.ref0, outN));
            const Vec3 f1 = Normalize(pose.ref1 - outN * Dot(pose.ref1, outN));
            return std::atan2(Dot(Cross(f1, f0), outN), Dot(f1, f0));
        }

        XpbdBody* BodyOf(std::vector<XpbdBody>& bodies, uint32_t id)
        {
            return id == XPBD_WORLD ? nullptr : &bodies[id];
        }
    }

    Vec3 CapsuleInvInertia(float mass, float radius, float halfHeight)
    {
        const float r2 = radius * radius;
        const float h = halfHeight;
        const float volCyl = ANIM_PI * r2 * 2.0f * h;
        const float volSph = 4.0f / 3.0f * ANIM_PI * r2 * radius;
        if (!(mass > 0.0f) || volCyl + volSph <= 0.0f)
            return {};
        const float mc = mass * volCyl / (volCyl + volSph);
        const float ms = mass - mc;
        const float axial = mc * r2 * 0.5f + ms * 0.4f * r2;
        const float perp = mc * (h * h / 3.0f + r2 * 0.25f) + ms * (0.4f * r2 + h * h + 0.75f * h * radius);
        return { 1.0f / perp, 1.0f / axial, 1.0f / perp };
    }

    void XpbdJointAngles(const XpbdJoint& joint, const std::vector<XpbdBody>& bodies, float& outSwing, float& outTwist)
    {
        const JointPose pose = PoseOf(joint, bodies);
        Vec3 n;
        outSwing = SwingAngle(pose, n);
        outTwist = TwistAngle(pose, n);
    }

    void XpbdSolver::Clear()
    {
        m_particles.clear();
        m_distances.clear();
        m_bodies.clear();
        m_joints.clear();
        m_candidateOffsets.clear();
        m_candidates.clear();
    }

    uint32_t XpbdSolver::AddBody(const Vec3& position, const Quat& rotation, float invMass, const Vec3& invInertia,
                                 float radius, float halfHeight)
    {
        XpbdBody b;
        b.position = position;
        b.prevPosition = position;
        b.rotation = QuatNormalize(rotation);
        b.prevRotation = b.rotation;
        b.invMass = std::max(0.0f, invMass);
        b.invInertia = b.invMass > 0.0f ? MaxV(invInertia, {}) : Vec3{};
        b.radius = std::max(0.0f, radius);
        b.halfHeight = std::max(0.0f, halfHeight);
        m_bodies.push_back(b);
        return static_cast<uint32_t>(m_bodies.size() - 1);
    }

    uint32_t XpbdSolver::AddJoint(uint32_t body0, uint32_t body1, const Vec3& at, const Vec3& twistAxis, const Vec3& reference,
                                  float maxSwing, float maxTwist, float compliance)
    {
        assert(body0 != body1);
        const Vec3 axis = Normalize(twistAxis, { 1.0f, 0.0f, 0.0f });
        const Vec3 ref = Normalize(reference - axis * Dot(reference, axis), AnyPerpendicular(axis));
        const auto toLocal = [&](uint32_t id, Vec3& anchor, Vec3& localAxis, Vec3& localRef)
        {
            if (id == XPBD_WORLD)
            {
                anchor = at;
                localAxis = axis;
                localRef = ref;
                return;
            }
            assert(id < m_bodies.size());
            const XpbdBody& b = m_bodies[id];
            const Quat inv = QuatConjugate(b.rotation);
            anchor = QuatRotate(inv, at - b.position);
            localAxis = QuatRotate(inv, axis);
            localRef = QuatRotate(inv, ref);
        };
        XpbdJoint j;
        j.body0 = body0;
        j.body1 = body1;
        toLocal(body0, j.anchor0, j.axis0, j.ref0);
        toLocal(body1, j.anchor1, j.axis1, j.ref1);
        j.compliance = std::max(0.0f, compliance);
        j.maxSwing = maxSwing;
        j.maxTwist = maxTwist;
        m_joints.push_back(j);
        return static_cast<uint32_t>(m_joints.size() - 1);
    }

    void XpbdSolver::SolveJoints(float alphaScale)
    {
        for (XpbdJoint& j : m_joints)
        {
            XpbdBody* b0 = BodyOf(m_bodies, j.body0);
            XpbdBody* b1 = BodyOf(m_bodies, j.body1);
            {
                const JointPose pose = PoseOf(j, m_bodies);
                ApplyPositional(b0, b1, pose.r0, pose.r1, pose.p0 - pose.p1, j.compliance * alphaScale, j.lambdaPos);
            }
            if (j.maxSwing >= 0.0f)
            {
                Vec3 n;
                const float swing = SwingAngle(PoseOf(j, m_bodies), n);
                if (swing > j.maxSwing)
                    ApplyAngular(b0, b1, n * (swing - j.maxSwing), 0.0f, j.lambdaSwing);
            }
            if (j.maxTwist >= 0.0f)
            {
                Vec3 n;
                const float twist = TwistAngle(PoseOf(j, m_bodies), n);
                const float limited = std::clamp(twist, -j.maxTwist, j.maxTwist);
                if (twist != limited)
                    ApplyAngular(b0, b1, n * (twist - limited), 0.0f, j.lambdaTwist);
            }
        }
    }

    void XpbdSolver::SolveBodyCollisions(const TriangleBvh* bvh, XpbdStepStats& stats)
    {
        const bool useBvh = bvh && !m_candidateOffsets.empty();
        const size_t base = m_particles.size();
        for (size_t i = 0; i < m_bodies.size(); ++i)
        {
            XpbdBody& b = m_bodies[i];
            if (b.invMass <= 0.0f)
                continue;
            // Contacts are inequalities with compliance 0, so lambda is not carried over.
            const auto push = [&](const Vec3& onBody, const Vec3& error, const Vec3& normal)
            {
                float lambda = 0.0f;
                ApplyPositional(&b, nullptr, onBody - b.position, {}, error, 0.0f, lambda);
                b.contact = true;
                b.contactNormal = normal;
                ++stats.contacts;
            };
            const int ends = b.halfHeight > 0.0f ? 2 : 1;
            Vec3 e0, e1;
            if (m_settings.useGround)
            {
                for (int k = 0; k < ends; ++k)
                {
                    CapsuleSegment(b.position, b.rotation, b.halfHeight, e0, e1);
                    const Vec3 bottom = (k == 0 ? e0 : e1) - Vec3{ 0.0f, b.radius, 0.0f };
                    if (bottom.y < m_settings.groundY)
                        push(bottom, { 0.0f, bottom.y - m_settings.groundY, 0.0f }, { 0.0f, 1.0f, 0.0f });
                }
            }
            if (!useBvh)
                continue;
            const std::vector<CollisionTriangle>& tris = bvh->Triangles();
            for (uint32_t k = m_candidateOffsets[base + i]; k < m_candidateOffsets[base + i + 1]; ++k)
            {
                const CollisionTriangle& t = tris[m_candidates[k]];
                const Vec3 n = Normalize(Cross(t.v1 - t.v0, t.v2 - t.v0));
                const Vec3 sideN = n * (Dot(b.prevPosition - t.v0, n) >= 0.0f ? 1.0f : -1.0f);
                // Both segment ends, then the closest segment point by alternating projection
                // (converges for the two convex sets when they do not intersect).
                // A sphere (one end) needs only its centre.
                for (int sample = 0; sample < (ends == 1 ? 1 : 3); ++sample)
                {
                    CapsuleSegment(b.position, b.rotation, b.halfHeight, e0, e1);
                    Vec3 s = sample == 0 ? e0 : e1;
                    if (sample == 2)
                    {
                        s = (e0 + e1) * 0.5f;
                        for (int it = 0; it < 4; ++it)
                            s = ClosestPointSegment(ClosestPointTriangle(s, t.v0, t.v1, t.v2), e0, e1);
                    }
                    const Vec3 c = ClosestPointTriangle(s, t.v0, t.v1, t.v2);
                    const Vec3 d = s - c;
                    const float dist = Length(d);
                    if (dist >= b.radius)
                        continue;
                    if (dist > 1e-6f && Dot(d, sideN) > 0.0f)
                    {
                        const Vec3 normal = d * (1.0f / dist);
                        push(s - normal * b.radius, normal * (dist - b.radius), normal);
                    }
                    else if (dist <= 1e-6f || -Dot(d, sideN) > 0.99f * dist)
                    {
                        // On or through the triangle: back to the start side along its normal.
                        // Behind the plane but beside an edge is left to the neighbouring faces,
                        // or a convex edge would throw the capsule onto this face's plane.
                        const float sd = Dot(s - t.v0, sideN);
                        push(s - sideN * b.radius, sideN * (sd - b.radius), sideN);
                    }
                }
            }
        }
    }

    uint32_t XpbdSolver::AddParticle(const Vec3& position, float invMass, float radius)
    {
        XpbdParticle p;
        p.position = position;
        p.prev = position;
        p.invMass = std::max(0.0f, invMass);
        p.radius = std::max(0.0f, radius);
        m_particles.push_back(p);
        return static_cast<uint32_t>(m_particles.size() - 1);
    }

    uint32_t XpbdSolver::AddDistance(uint32_t a, uint32_t b, float compliance, float restLength)
    {
        XpbdDistanceConstraint c;
        c.a = a;
        c.b = b;
        c.compliance = std::max(0.0f, compliance);
        c.restLength = restLength >= 0.0f ? restLength
            : Length(m_particles[a].position - m_particles[b].position);
        m_distances.push_back(c);
        return static_cast<uint32_t>(m_distances.size() - 1);
    }

    void XpbdSolver::SolveDistances(float alphaScale)
    {
        for (XpbdDistanceConstraint& c : m_distances)
        {
            XpbdParticle& pa = m_particles[c.a];
            XpbdParticle& pb = m_particles[c.b];
            const float wSum = pa.invMass + pb.invMass;
            const float alpha = c.compliance * alphaScale;
            if (wSum + alpha <= 0.0f)
                continue;
            const Vec3 delta = pa.position - pb.position;
            const float len = Length(delta);
            if (len < 1e-9f)
                continue;
            const Vec3 n = delta * (1.0f / len);
            const float C = len - c.restLength;
            const float dl = (-C - alpha * c.lambda) / (wSum + alpha);
            pa.position = pa.position + n * (pa.invMass * dl);
            pb.position = pb.position - n * (pb.invMass * dl);
            c.lambda += dl;
        }
    }

    void XpbdSolver::SolveCollisions(const TriangleBvh* bvh, XpbdStepStats& stats)
    {
        const bool useBvh = bvh && !m_candidateOffsets.empty();
        for (size_t i = 0; i < m_particles.size(); ++i)
        {
            XpbdParticle& p = m_particles[i];
            if (p.invMass <= 0.0f)
                continue;
            if (m_settings.useGround && p.position.y < m_settings.groundY + p.radius)
            {
                p.position.y = m_settings.groundY + p.radius;
                p.contact = true;
                p.contactNormal = { 0.0f, 1.0f, 0.0f };
                ++stats.contacts;
            }
            if (!useBvh)
                continue;
            const std::vector<CollisionTriangle>& tris = bvh->Triangles();
            for (uint32_t k = m_candidateOffsets[i]; k < m_candidateOffsets[i + 1]; ++k)
            {
                const CollisionTriangle& t = tris[m_candidates[k]];
                const Vec3 n = Normalize(Cross(t.v1 - t.v0, t.v2 - t.v0));
                const float sPrev = Dot(p.prev - t.v0, n);
                const float sNow = Dot(p.position - t.v0, n);
                const Vec3 sideN = n * (sPrev >= 0.0f ? 1.0f : -1.0f);
                // Crossed the triangle during this sub-step: back to the start side.
                if ((sPrev >= 0.0f) != (sNow >= 0.0f) && sPrev != sNow)
                {
                    const Vec3 hit = p.prev + (p.position - p.prev) * (sPrev / (sPrev - sNow));
                    const Vec3 onTri = ClosestPointTriangle(hit, t.v0, t.v1, t.v2);
                    if (LengthSq(onTri - hit) < 1e-8f)
                    {
                        p.position = hit + sideN * p.radius;
                        p.contact = true;
                        p.contactNormal = sideN;
                        ++stats.contacts;
                        continue;
                    }
                }
                const Vec3 c = ClosestPointTriangle(p.position, t.v0, t.v1, t.v2);
                const Vec3 d = p.position - c;
                const float dist = Length(d);
                if (dist >= p.radius)
                    continue;
                const Vec3 pushN = dist > 1e-6f ? d * (1.0f / dist) : sideN;
                p.position = c + pushN * p.radius;
                p.contact = true;
                p.contactNormal = pushN;
                ++stats.contacts;
            }
        }
    }

    XpbdStepStats XpbdSolver::Step(float dt, const TriangleBvh* bvh)
    {
        XpbdStepStats stats;
        const int substeps = std::max(1, m_settings.substeps);
        const int iterations = std::max(1, m_settings.iterations);
        if (!(dt > 0.0f) || (m_particles.empty() && m_bodies.empty()))
            return stats;
        const float h = dt / static_cast<float>(substeps);
        const float alphaScale = 1.0f / (h * h);
        const bool useBvh = bvh && !bvh->Empty();
        const float keep = 1.0f - std::clamp(m_settings.friction, 0.0f, 1.0f);

        for (int s = 0; s < substeps; ++s)
        {
            for (XpbdParticle& p : m_particles)
            {
                p.prev = p.position;
                p.contact = false;
                if (p.invMass <= 0.0f)
                {
                    p.velocity = {};
                    continue;
                }
                p.velocity = p.velocity + m_settings.gravity * h;
                p.position = p.position + p.velocity * h;
            }
            for (XpbdBody& b : m_bodies)
            {
                b.prevPosition = b.position;
                b.prevRotation = b.rotation;
                b.contact = false;
                if (b.invMass <= 0.0f)
                {
                    b.velocity = {};
                    b.angularVelocity = {};
                    continue;
                }
                b.velocity = b.velocity + m_settings.gravity * h;
                b.position = b.position + b.velocity * h;
                // omega += h I^-1 (-(omega x I omega)) in body space (no external torque).
                const Vec3& invI = b.invInertia;
                if (invI.x > 0.0f && invI.y > 0.0f && invI.z > 0.0f)
                {
                    Vec3 w = QuatRotate(QuatConjugate(b.rotation), b.angularVelocity);
                    const Vec3 iw{ w.x / invI.x, w.y / invI.y, w.z / invI.z };
                    w = w + MulComponents(invI, Cross(iw, w)) * h;
                    b.angularVelocity = QuatRotate(b.rotation, w);
                }
                RotateBody(b, b.angularVelocity * h);
            }
            for (XpbdDistanceConstraint& c : m_distances)
                c.lambda = 0.0f;
            for (XpbdJoint& j : m_joints)
                j.lambdaPos = j.lambdaSwing = j.lambdaTwist = 0.0f;

            m_candidateOffsets.clear();
            m_candidates.clear();
            if (useBvh)
            {
                m_candidateOffsets.reserve(m_particles.size() + m_bodies.size() + 1);
                const auto query = [&](const Vec3& lo, const Vec3& hi)
                {
                    m_query.clear();
                    bvh->QueryAabb(lo, hi, m_query);
                    m_candidates.insert(m_candidates.end(), m_query.begin(), m_query.end());
                };
                for (const XpbdParticle& p : m_particles)
                {
                    m_candidateOffsets.push_back(static_cast<uint32_t>(m_candidates.size()));
                    if (p.invMass <= 0.0f)
                        continue;
                    const Vec3 r{ p.radius, p.radius, p.radius };
                    query(MinV(p.prev, p.position) - r, MaxV(p.prev, p.position) + r);
                }
                for (const XpbdBody& b : m_bodies)
                {
                    m_candidateOffsets.push_back(static_cast<uint32_t>(m_candidates.size()));
                    if (b.invMass <= 0.0f)
                        continue;
                    Vec3 a0, a1, c0, c1;
                    CapsuleSegment(b.prevPosition, b.prevRotation, b.halfHeight, a0, a1);
                    CapsuleSegment(b.position, b.rotation, b.halfHeight, c0, c1);
                    const Vec3 r{ b.radius, b.radius, b.radius };
                    query(MinV(MinV(a0, a1), MinV(c0, c1)) - r, MaxV(MaxV(a0, a1), MaxV(c0, c1)) + r);
                }
                m_candidateOffsets.push_back(static_cast<uint32_t>(m_candidates.size()));
                stats.candidates += static_cast<uint32_t>(m_candidates.size());
            }

            for (int it = 0; it < iterations; ++it)
            {
                SolveDistances(alphaScale);
                SolveJoints(alphaScale);
                SolveCollisions(useBvh ? bvh : nullptr, stats);
                SolveBodyCollisions(useBvh ? bvh : nullptr, stats);
            }

            for (XpbdParticle& p : m_particles)
            {
                if (p.invMass <= 0.0f)
                    continue;
                p.velocity = (p.position - p.prev) * (1.0f / h);
                if (p.contact)
                {
                    const Vec3 vn = p.contactNormal * Dot(p.velocity, p.contactNormal);
                    p.velocity = vn + (p.velocity - vn) * keep;
                }
            }
            for (XpbdBody& b : m_bodies)
            {
                if (b.invMass <= 0.0f)
                    continue;
                b.velocity = (b.position - b.prevPosition) * (1.0f / h);
                const Quat dq = QuatMul(b.rotation, QuatConjugate(b.prevRotation));
                b.angularVelocity = Vec3{ dq.x, dq.y, dq.z } * ((dq.w >= 0.0f ? 2.0f : -2.0f) / h);
                if (b.contact)
                {
                    const Vec3 vn = b.contactNormal * Dot(b.velocity, b.contactNormal);
                    b.velocity = vn + (b.velocity - vn) * keep;
                    b.angularVelocity = b.angularVelocity * keep;
                }
            }
            ++stats.subSteps;
        }

        for (const XpbdDistanceConstraint& c : m_distances)
        {
            if (c.restLength <= 0.0f)
                continue;
            const float len = Length(m_particles[c.a].position - m_particles[c.b].position);
            stats.maxStretch = std::max(stats.maxStretch, std::fabs(len - c.restLength) / c.restLength);
        }
        for (const XpbdJoint& j : m_joints)
        {
            const JointPose pose = PoseOf(j, m_bodies);
            stats.maxJointError = std::max(stats.maxJointError, Length(pose.p0 - pose.p1));
            Vec3 n;
            if (j.maxSwing >= 0.0f)
                stats.maxLimitExcess = std::max(stats.maxLimitExcess, SwingAngle(pose, n) - j.maxSwing);
            if (j.maxTwist >= 0.0f)
                stats.maxLimitExcess = std::max(stats.maxLimitExcess, std::fabs(TwistAngle(pose, n)) - j.maxTwist);
        }
        return stats;
    }

    namespace
    {
        class Report
        {
        public:
            void Check(const std::string& name, bool pass, const std::string& detail)
            {
                ++m_total;
                if (pass) ++m_passed;
                m_text << (pass ? "ok " : "FAIL ") << name << " " << detail << "\n";
            }
            std::string Finish()
            {
                std::ostringstream out;
                out << "xpbd selftest: " << m_passed << "/" << m_total << " passed\n" << m_text.str();
                return out.str();
            }
        private:
            std::ostringstream m_text;
            int m_passed = 0;
            int m_total = 0;
        };

        std::string F(const char* label, double value)
        {
            std::ostringstream s;
            s << label << "=" << std::fixed << std::setprecision(4) << value;
            return s.str();
        }

        void AddQuad(std::vector<CollisionTriangle>& out, const Vec3& p0, const Vec3& p1, const Vec3& p2, const Vec3& p3)
        {
            out.push_back({ p0, p1, p2 });
            out.push_back({ p0, p2, p3 });
        }

        constexpr float kDt = 1.0f / 60.0f;
    }

    std::string RunXpbdSelfTest()
    {
        Report report;
        const float g = 9.81f;

        // Pendulum: L = 1, theta0 = 0.1 rad, period 2 pi sqrt(L/g) (small angle).
        {
            XpbdSolver solver;
            XpbdSettings settings;
            settings.useGround = false;
            solver.SetSettings(settings);
            const float L = 1.0f;
            const float theta = 0.1f;
            solver.AddParticle({ 0.0f, 2.0f, 0.0f }, 0.0f, 0.0f);
            solver.AddParticle({ L * std::sin(theta), 2.0f - L * std::cos(theta), 0.0f }, 1.0f, 0.0f);
            solver.AddDistance(0, 1, 0.0f);
            // Times of downward x zero crossings (linear interpolation within a frame).
            std::vector<double> crossings;
            float prevX = solver.Particles()[1].position.x;
            for (int f = 1; f <= 60 * 8 && crossings.size() < 4; ++f)
            {
                solver.Step(kDt, nullptr);
                const float x = solver.Particles()[1].position.x;
                if (prevX > 0.0f && x <= 0.0f)
                    crossings.push_back((f - 1 + prevX / (prevX - x)) * kDt);
                prevX = x;
            }
            const double expected = 2.0 * 3.14159265358979 * std::sqrt(L / g);
            double period = 0.0;
            if (crossings.size() >= 2)
                period = (crossings.back() - crossings.front()) / static_cast<double>(crossings.size() - 1);
            const double err = std::fabs(period - expected) / expected;
            report.Check("pendulum_period", crossings.size() >= 2 && err < 0.01,
                F("period", period) + " " + F("expected", expected) + " " + F("relErr", err));
        }

        // Rigid chain of 10 links falling from horizontal: length kept.
        {
            XpbdSolver solver;
            XpbdSettings settings;
            settings.useGround = false;
            solver.SetSettings(settings);
            const int links = 10;
            const float link = 0.2f;
            for (int i = 0; i <= links; ++i)
                solver.AddParticle({ link * i, 3.0f, 0.0f }, i == 0 ? 0.0f : 1.0f, 0.0f);
            for (int i = 0; i < links; ++i)
                solver.AddDistance(static_cast<uint32_t>(i), static_cast<uint32_t>(i + 1), 0.0f);
            float worst = 0.0f;
            for (int f = 0; f < 180; ++f)
                worst = std::max(worst, solver.Step(kDt, nullptr).maxStretch);
            // Peak over the whole swing (the free end whips past the bottom): 0.0111 measured at the
            // default 10 substeps x 1 iteration (2026-11-28).
            report.Check("chain_length", worst < 2e-2f, F("maxStretch", worst));
        }

        // Compliant hanging weight: static stretch = m g compliance.
        {
            XpbdSolver solver;
            XpbdSettings settings;
            settings.useGround = false;
            solver.SetSettings(settings);
            const float compliance = 1e-3f;
            const float invMass = 0.5f;
            solver.AddParticle({ 0.0f, 3.0f, 0.0f }, 0.0f, 0.0f);
            solver.AddParticle({ 0.0f, 2.0f, 0.0f }, invMass, 0.0f);
            solver.AddDistance(0, 1, compliance, 1.0f);
            double sum = 0.0;
            const int frames = 300;
            for (int f = 0; f < frames; ++f)
            {
                solver.Step(kDt, nullptr);
                sum += (3.0f - solver.Particles()[1].position.y) - 1.0f;
            }
            const double mean = sum / frames;
            const double expected = (1.0 / invMass) * g * compliance;
            const double err = std::fabs(mean - expected) / expected;
            report.Check("compliant_stretch", err < 0.05,
                F("meanStretch", mean) + " " + F("expected", expected) + " " + F("relErr", err));
        }

        // Ground plane: a dropped particle stays at y >= radius.
        {
            XpbdSolver solver;
            const float r = 0.05f;
            solver.AddParticle({ 0.0f, 2.0f, 0.0f }, 1.0f, r);
            float minY = 1e9f;
            for (int f = 0; f < 120; ++f)
            {
                solver.Step(kDt, nullptr);
                minY = std::min(minY, solver.Particles()[0].position.y);
            }
            const float endY = solver.Particles()[0].position.y;
            report.Check("ground", minY >= r - 1e-4f && std::fabs(endY - r) < 1e-3f,
                F("minY", minY) + " " + F("endY", endY));
        }

        // BVH plate at y = 1: fast particles (moves > radius per sub-step) do not tunnel.
        {
            std::vector<CollisionTriangle> tris;
            AddQuad(tris, { -2.0f, 1.0f, -2.0f }, { -2.0f, 1.0f, 2.0f }, { 2.0f, 1.0f, 2.0f }, { 2.0f, 1.0f, -2.0f });
            TriangleBvh bvh;
            bvh.Build(tris);
            for (float speed : { 20.0f, 60.0f })
            {
                XpbdSolver solver;
                XpbdSettings settings;
                settings.groundY = -10.0f;
                solver.SetSettings(settings);
                const float r = 0.05f;
                const uint32_t id = solver.AddParticle({ 0.3f, 1.5f, -0.2f }, 1.0f, r);
                solver.Particles()[id].velocity = { 0.0f, -speed, 0.0f };
                float minY = 1e9f;
                uint32_t contacts = 0;
                for (int f = 0; f < 60; ++f)
                {
                    const XpbdStepStats st = solver.Step(kDt, &bvh);
                    contacts += st.contacts;
                    minY = std::min(minY, solver.Particles()[id].position.y);
                }
                report.Check(speed < 30.0f ? "plate_20" : "plate_60", minY >= 1.0f + r - 1e-3f && contacts > 0,
                    F("minY", minY) + " contacts=" + std::to_string(contacts));
            }
        }

        // 30 deg slope (down toward +x), friction 0: stays on top and slides downhill.
        {
            const float slope = 30.0f * 3.14159265f / 180.0f;
            const float t = std::tan(slope);
            std::vector<CollisionTriangle> tris;
            AddQuad(tris, { -5.0f, 5.0f * t, -2.0f }, { -5.0f, 5.0f * t, 2.0f }, { 5.0f, -5.0f * t, 2.0f }, { 5.0f, -5.0f * t, -2.0f });
            TriangleBvh bvh;
            bvh.Build(tris);
            const Vec3 up{ std::sin(slope), std::cos(slope), 0.0f };   // plane normal (through the origin)
            XpbdSolver solver;
            XpbdSettings settings;
            settings.groundY = -10.0f;
            settings.friction = 0.0f;
            solver.SetSettings(settings);
            const float r = 0.05f;
            solver.AddParticle(up * (r + 0.01f), 1.0f, r);
            float minDist = 1e9f;
            for (int f = 0; f < 60; ++f)
            {
                solver.Step(kDt, &bvh);
                minDist = std::min(minDist, Dot(solver.Particles()[0].position, up));
            }
            const float x = solver.Particles()[0].position.x;
            // Frictionless slide: s = 0.5 g sin(theta) t^2 along the slope, x = s cos(theta).
            const float expectedX = 0.5f * g * std::sin(slope) * std::cos(slope);
            report.Check("slope", minDist >= r - 1e-3f && std::fabs(x - expectedX) < 0.1f * expectedX,
                F("minDist", minDist) + " " + F("x", x) + " " + F("expectedX", expectedX));
        }

        constexpr float DEG = Renderer::Anim::ANIM_PI / 180.0f;
        const Quat alongX = QuatFromTo({ 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f });   // capsule axis -> +x

        // Physical pendulum: capsule (r 0.05, half height 0.4, m 1) hung from a world joint at the top end
        // of its segment (d = 0.4), theta0 = 0.1 rad. Period 2 pi sqrt((I + m d^2) / (m g d)).
        // (A point joint is solved along the current gap only, as in the paper: with a lever much longer
        // than the body's radius of gyration, e.g. a 0.1 m sphere 1 m below the pivot, the gap stays
        // at about 1 cm at 10 sub-steps; measured 2026-12-02.)
        {
            XpbdSolver solver;
            XpbdSettings settings;
            settings.useGround = false;
            solver.SetSettings(settings);
            const float rc = 0.05f;
            const float d = 0.4f;
            const float theta = 0.1f;
            const Quat tilt = QuatFromAxisAngle({ 0.0f, 0.0f, 1.0f }, theta);
            solver.AddBody({ d * std::sin(theta), 2.0f - d * std::cos(theta), 0.0f }, tilt, 1.0f,
                           CapsuleInvInertia(1.0f, rc, d), rc, d);
            solver.AddJoint(XPBD_WORLD, 0, { 0.0f, 2.0f, 0.0f }, { 0.0f, -1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, -1.0f, -1.0f);
            std::vector<double> crossings;
            float prevX = solver.Bodies()[0].position.x;
            float jointError = 0.0f;
            for (int f = 1; f <= 60 * 8 && crossings.size() < 4; ++f)
            {
                jointError = std::max(jointError, solver.Step(kDt, nullptr).maxJointError);
                const float x = solver.Bodies()[0].position.x;
                if (prevX > 0.0f && x <= 0.0f)
                    crossings.push_back((f - 1 + prevX / (prevX - x)) * kDt);
                prevX = x;
            }
            const double inertia = 1.0 / CapsuleInvInertia(1.0f, rc, d).x + d * d;
            const double expected = 2.0 * 3.14159265358979 * std::sqrt(inertia / (g * d));
            double period = 0.0;
            if (crossings.size() >= 2)
                period = (crossings.back() - crossings.front()) / static_cast<double>(crossings.size() - 1);
            const double err = std::fabs(period - expected) / expected;
            report.Check("rigid_pendulum_period", crossings.size() >= 2 && err < 0.01 && jointError < 1e-3f,
                F("period", period) + " " + F("expected", expected) + " " + F("relErr", err) + " " + F("jointError", jointError));
        }

        // Cone limit: a horizontal capsule hinged at its end on a world joint (twist axis +x) falls under
        // gravity; the swing must stop at 30 deg (free it would reach 90) and rest there.
        {
            XpbdSolver solver;
            XpbdSettings settings;
            settings.useGround = false;
            solver.SetSettings(settings);
            const float rc = 0.05f;
            const float hh = 0.2f;
            solver.AddBody({ hh + rc, 2.0f, 0.0f }, alongX, 1.0f, CapsuleInvInertia(1.0f, rc, hh), rc, hh);
            solver.AddJoint(XPBD_WORLD, 0, { 0.0f, 2.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, 30.0f * DEG, -1.0f);
            float maxSwing = 0.0f;
            float swing = 0.0f;
            float twist = 0.0f;
            float jointError = 0.0f;
            for (int f = 0; f < 120; ++f)
            {
                jointError = std::max(jointError, solver.Step(kDt, nullptr).maxJointError);
                XpbdJointAngles(solver.Joints()[0], solver.Bodies(), swing, twist);
                maxSwing = std::max(maxSwing, swing);
            }
            report.Check("cone_limit", maxSwing < 31.0f * DEG && swing > 28.0f * DEG && jointError < 1e-3f,
                F("maxSwingDeg", maxSwing / DEG) + " " + F("endSwingDeg", swing / DEG) + " " + F("jointError", jointError));
        }

        // Twist limit: the same capsule spun about its own axis at 5 rad/s without gravity stops at 20 deg.
        {
            XpbdSolver solver;
            XpbdSettings settings;
            settings.useGround = false;
            settings.gravity = {};
            solver.SetSettings(settings);
            const float rc = 0.05f;
            const float hh = 0.2f;
            solver.AddBody({ hh + rc, 2.0f, 0.0f }, alongX, 1.0f, CapsuleInvInertia(1.0f, rc, hh), rc, hh);
            solver.Bodies()[0].angularVelocity = { 5.0f, 0.0f, 0.0f };
            solver.AddJoint(XPBD_WORLD, 0, { 0.0f, 2.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, -1.0f, 20.0f * DEG);
            float maxTwist = 0.0f;
            float maxSwing = 0.0f;
            for (int f = 0; f < 60; ++f)
            {
                solver.Step(kDt, nullptr);
                float swing = 0.0f;
                float twist = 0.0f;
                XpbdJointAngles(solver.Joints()[0], solver.Bodies(), swing, twist);
                maxTwist = std::max(maxTwist, std::fabs(twist));
                maxSwing = std::max(maxSwing, swing);
            }
            report.Check("twist_limit", maxTwist < 21.0f * DEG && maxTwist > 19.0f * DEG && maxSwing < 1.0f * DEG,
                F("maxTwistDeg", maxTwist / DEG) + " " + F("maxSwingDeg", maxSwing / DEG));
        }

        // Capsule dropped tilted 20 deg onto the ground (and onto a BVH plate at y = 1): it never sinks
        // in and ends lying flat, both segment ends at the radius above the surface.
        {
            std::vector<CollisionTriangle> tris;
            AddQuad(tris, { -2.0f, 1.0f, -2.0f }, { -2.0f, 1.0f, 2.0f }, { 2.0f, 1.0f, 2.0f }, { 2.0f, 1.0f, -2.0f });
            TriangleBvh bvh;
            bvh.Build(tris);
            for (const bool plate : { false, true })
            {
                XpbdSolver solver;
                XpbdSettings settings;
                settings.groundY = plate ? -10.0f : 0.0f;
                solver.SetSettings(settings);
                const float surface = plate ? 1.0f : 0.0f;
                const float rc = 0.05f;
                const float hh = 0.2f;
                const Quat tilt = QuatMul(QuatFromAxisAngle({ 0.0f, 0.0f, 1.0f }, 20.0f * DEG), alongX);
                solver.AddBody({ 0.3f, surface + 0.5f, -0.2f }, tilt, 1.0f, CapsuleInvInertia(1.0f, rc, hh), rc, hh);
                float minBottom = 1e9f;
                uint32_t contacts = 0;
                Vec3 e0, e1;
                for (int f = 0; f < 120; ++f)
                {
                    contacts += solver.Step(kDt, plate ? &bvh : nullptr).contacts;
                    const XpbdBody& b = solver.Bodies()[0];
                    CapsuleSegment(b.position, b.rotation, b.halfHeight, e0, e1);
                    minBottom = std::min(minBottom, std::min(e0.y, e1.y) - rc - surface);
                }
                const float end0 = e0.y - rc - surface;
                const float end1 = e1.y - rc - surface;
                report.Check(plate ? "capsule_plate" : "capsule_ground",
                    minBottom > -1e-3f && std::fabs(end0) < 2e-3f && std::fabs(end1) < 2e-3f && contacts > 0,
                    F("minBottom", minBottom) + " " + F("end0", end0) + " " + F("end1", end1) + " contacts=" + std::to_string(contacts));
            }
        }

        // Capsule over a convex box edge (top y = 1, side x = 0), its outer end below the top plane
        // beside the side face: it rests on the top face and is not thrown up (seen at 5.3 m/s before).
        {
            std::vector<CollisionTriangle> tris;
            AddQuad(tris, { -2.0f, 1.0f, -2.0f }, { -2.0f, 1.0f, 2.0f }, { 0.0f, 1.0f, 2.0f }, { 0.0f, 1.0f, -2.0f });
            AddQuad(tris, { 0.0f, 1.0f, -2.0f }, { 0.0f, 1.0f, 2.0f }, { 0.0f, -2.0f, 2.0f }, { 0.0f, -2.0f, -2.0f });
            TriangleBvh bvh;
            bvh.Build(tris);
            XpbdSolver solver;
            const Quat tilt = QuatMul(QuatFromAxisAngle({ 0.0f, 0.0f, 1.0f }, -10.0f * DEG), alongX);
            solver.AddBody({ -0.05f, 1.2f, 0.0f }, tilt, 1.0f, CapsuleInvInertia(1.0f, 0.05f, 0.15f), 0.05f, 0.15f);
            float maxUp = 0.0f;
            for (int f = 0; f < 120; ++f)
            {
                solver.Step(kDt, &bvh);
                maxUp = std::max(maxUp, solver.Bodies()[0].velocity.y);
            }
            const Vec3 p = solver.Bodies()[0].position;
            report.Check("capsule_edge", maxUp < 0.1f && std::fabs(p.x + 0.05f) < 0.05f && std::fabs(p.y - 1.05f) < 0.02f,
                F("maxUpVel", maxUp) + " " + F("x", p.x) + " " + F("y", p.y));
        }

        return report.Finish();
    }
}
