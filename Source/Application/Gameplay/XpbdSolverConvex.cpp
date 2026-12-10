#include "Gameplay/XpbdSolver.h"
#include "Gameplay/XpbdSolverInternal.h"

#include <algorithm>
#include <cassert>
#include <cfloat>
#include <cmath>
#include <iomanip>
#include <sstream>

// Convex hull bodies of XpbdSolver: contacts with the ground, other hulls, capsules and BVH triangles
// (SAT with vertex-face and edge-edge pushes), broad phase, box helpers.
namespace SasamiEngine::inline Application::Gameplay::XpbdDetail
{
    namespace
    {
        // Closest points of segments p1-q1 and p2-q2 (Ericson 2005, 5.1.9).
        void ClosestPointsSegments(const Vec3& p1, const Vec3& q1, const Vec3& p2, const Vec3& q2, Vec3& c1, Vec3& c2)
        {
            const Vec3 d1 = q1 - p1;
            const Vec3 d2 = q2 - p2;
            const Vec3 r = p1 - p2;
            const float a = Dot(d1, d1);
            const float e = Dot(d2, d2);
            const float f = Dot(d2, r);
            float s = 0.0f;
            float t = 0.0f;
            if (a > 1e-12f && e <= 1e-12f)
                s = std::clamp(-Dot(d1, r) / a, 0.0f, 1.0f);
            else if (a <= 1e-12f && e > 1e-12f)
                t = std::clamp(f / e, 0.0f, 1.0f);
            else if (a > 1e-12f)
            {
                const float b = Dot(d1, d2);
                const float c = Dot(d1, r);
                const float denom = a * e - b * b;
                s = denom > 1e-12f ? std::clamp((b * f - c * e) / denom, 0.0f, 1.0f) : 0.0f;
                t = (b * s + f) / e;
                if (t < 0.0f)
                {
                    t = 0.0f;
                    s = std::clamp(-c / a, 0.0f, 1.0f);
                }
                else if (t > 1.0f)
                {
                    t = 1.0f;
                    s = std::clamp((b - c) / a, 0.0f, 1.0f);
                }
            }
            c1 = p1 + d1 * s;
            c2 = p2 + d2 * t;
        }
    }

    // One side of a contact pair in world space: a hull body, a capsule body (segment of 1 or 2
    // vertices plus its radius) or a fixed triangle (body XPBD_WORLD).
    struct ConvexSide
    {
        enum class Kind { Hull, Capsule, Triangle };
        Kind kind = Kind::Hull;
        uint32_t body = XPBD_WORLD;
        const XpbdConvexHull* hull = nullptr;
        const CollisionTriangle* triangle = nullptr;
        Vec3 sideNormal{};             // triangle: unit, toward the other body's sub-step start
        float radius = 0.0f;           // capsule
        std::vector<Vec3> vertices;
        std::vector<Vec3> normals;     // outward faces
        std::vector<Vec3> edgeDirections;
        std::vector<std::pair<uint32_t, uint32_t>> edges;

        void Load(const std::vector<XpbdBody>& bodies)
        {
            vertices.clear();
            normals.clear();
            edgeDirections.clear();
            radius = 0.0f;
            if (kind == Kind::Triangle)
            {
                vertices = { triangle->v0, triangle->v1, triangle->v2 };
                normals.push_back(sideNormal);
                for (const auto& [i, j] : edges)
                    edgeDirections.push_back(Normalize(vertices[j] - vertices[i]));
                return;
            }
            const XpbdBody& b = bodies[body];
            if (kind == Kind::Capsule)
            {
                radius = b.radius;
                const Vec3 axis = QuatRotate(b.rotation, Vec3{ 0.0f, b.halfHeight, 0.0f });
                vertices.push_back(b.position - axis);
                if (b.halfHeight > 0.0f)
                {
                    vertices.push_back(b.position + axis);
                    edgeDirections.push_back(Normalize(axis));
                }
                return;
            }
            for (const Vec3& v : hull->vertices)
                vertices.push_back(b.position + QuatRotate(b.rotation, v));
            for (const XpbdPlane& p : hull->planes)
                normals.push_back(QuatRotate(b.rotation, p.normal));
            for (const Vec3& d : hull->edgeDirections)
                edgeDirections.push_back(QuatRotate(b.rotation, d));
        }

        // Range of Dot(n, x) over the side (capsules include the radius).
        void Extent(const Vec3& n, float& lo, float& hi) const
        {
            lo = FLT_MAX;
            hi = -FLT_MAX;
            for (const Vec3& v : vertices)
            {
                lo = std::min(lo, Dot(n, v));
                hi = std::max(hi, Dot(n, v));
            }
            lo -= radius;
            hi += radius;
        }

        // How far p (inside) moves along unit dir to leave the side grown by `grow` (exact for hulls and
        // triangles; for a capsule, leaves the sphere at p's closest segment point).
        float ExitDistance(const std::vector<XpbdBody>& bodies, const Vec3& p, const Vec3& dir, float grow) const
        {
            if (kind == Kind::Capsule)
            {
                const Vec3 w = p - ClosestPointSegment(p, vertices.front(), vertices.back());
                const float r = radius + grow;
                const float wd = Dot(w, dir);
                return std::max(0.0f, wd + std::sqrt(std::max(0.0f, wd * wd - LengthSq(w) + r * r)));
            }
            if (kind == Kind::Triangle)
            {
                const float d = Dot(sideNormal, dir);
                return d > 1e-6f ? std::max(0.0f, (Dot(sideNormal, vertices[0] - p) + grow) / d) : 0.0f;
            }
            const XpbdBody& b = bodies[body];
            const Quat inv = QuatConjugate(b.rotation);
            const Vec3 local = QuatRotate(inv, p - b.position);
            const Vec3 localDir = QuatRotate(inv, dir);
            // Planes p is already outside of (within Contains' tolerance, e.g. the side faces of an
            // equal box stacked on it) do not stop it.
            float t = FLT_MAX;
            for (const XpbdPlane& plane : hull->planes)
            {
                const float d = Dot(plane.normal, localDir);
                const float room = plane.offset + grow - Dot(plane.normal, local);
                if (d > 1e-6f && room > 0.0f)
                    t = std::min(t, room / d);
            }
            return t == FLT_MAX ? 0.0f : std::max(0.0f, t);
        }

        // p inside, or at most tolerance outside (a triangle counts behind its plane over its area).
        bool Contains(const std::vector<XpbdBody>& bodies, const Vec3& p, float tolerance) const
        {
            if (kind == Kind::Capsule)
            {
                const float r = radius + tolerance;
                return LengthSq(p - ClosestPointSegment(p, vertices.front(), vertices.back())) < r * r;
            }
            if (kind == Kind::Triangle)
            {
                if (Dot(sideNormal, p - vertices[0]) >= tolerance)
                    return false;
                const float winding = Dot(Cross(vertices[1] - vertices[0], vertices[2] - vertices[0]), sideNormal) >= 0.0f ? 1.0f : -1.0f;
                for (const auto& [i, j] : edges)
                {
                    const Vec3 e = vertices[j] - vertices[i];
                    if (winding * Dot(Cross(e, p - vertices[i]), sideNormal) < -tolerance * Length(e))
                        return false;
                }
                return true;
            }
            const XpbdBody& b = bodies[body];
            const Vec3 local = QuatRotate(QuatConjugate(b.rotation), p - b.position);
            for (const XpbdPlane& plane : hull->planes)
                if (Dot(plane.normal, local) - plane.offset >= tolerance)
                    return false;
            return true;
        }
    };
}

namespace SasamiEngine::inline Application::Gameplay
{
    using namespace Renderer::Anim;
    using namespace XpbdDetail;

    XpbdConvexHull MakeBoxHull(const Vec3& halfExtents)
    {
        XpbdConvexHull hull;
        for (int i = 0; i < 8; ++i)
            hull.vertices.push_back({ (i & 1) ? halfExtents.x : -halfExtents.x, (i & 2) ? halfExtents.y : -halfExtents.y,
                                      (i & 4) ? halfExtents.z : -halfExtents.z });
        for (const float s : { 1.0f, -1.0f })
        {
            hull.planes.push_back({ { s, 0.0f, 0.0f }, halfExtents.x });
            hull.planes.push_back({ { 0.0f, s, 0.0f }, halfExtents.y });
            hull.planes.push_back({ { 0.0f, 0.0f, s }, halfExtents.z });
        }
        return hull;
    }

    Vec3 BoxInvInertia(float mass, const Vec3& halfExtents)
    {
        if (!(mass > 0.0f))
            return {};
        const Vec3 h2 = MulComponents(halfExtents, halfExtents);
        const auto inv = [&](float a2, float b2) { return a2 + b2 > 0.0f ? 3.0f / (mass * (a2 + b2)) : 0.0f; };
        return { inv(h2.y, h2.z), inv(h2.x, h2.z), inv(h2.x, h2.y) };
    }

    uint32_t XpbdSolver::AddHull(XpbdConvexHull hull)
    {
        hull.boundRadius = 0.0f;
        for (const Vec3& v : hull.vertices)
            hull.boundRadius = std::max(hull.boundRadius, Length(v));
        hull.edges.clear();
        hull.edgeDirections.clear();
        const float eps = 1e-4f * std::max(hull.boundRadius, 1e-3f);
        for (uint32_t i = 0; i < hull.vertices.size(); ++i)
            for (uint32_t j = i + 1; j < hull.vertices.size(); ++j)
            {
                const Vec3& vi = hull.vertices[i];
                const Vec3& vj = hull.vertices[j];
                // Both on two planes that are not (nearly) the same.
                const Vec3* first = nullptr;
                bool edge = false;
                for (const XpbdPlane& p : hull.planes)
                {
                    if (std::fabs(Dot(p.normal, vi) - p.offset) >= eps || std::fabs(Dot(p.normal, vj) - p.offset) >= eps)
                        continue;
                    if (!first)
                        first = &p.normal;
                    else if (Dot(*first, p.normal) < 0.9999f)
                    {
                        edge = true;
                        break;
                    }
                }
                if (!edge)
                    continue;
                hull.edges.push_back({ i, j });
                const Vec3 d = Normalize(vj - vi);
                if (std::none_of(hull.edgeDirections.begin(), hull.edgeDirections.end(),
                                 [&](const Vec3& e) { return LengthSq(Cross(e, d)) < 1e-6f; }))
                    hull.edgeDirections.push_back(d);
            }
        m_hulls.push_back(std::move(hull));
        return static_cast<uint32_t>(m_hulls.size() - 1);
    }

    uint32_t XpbdSolver::AddHullBody(const Vec3& position, const Quat& rotation, float invMass, const Vec3& invInertia, uint32_t hull)
    {
        assert(hull < m_hulls.size());
        const uint32_t id = AddBody(position, rotation, invMass, invInertia, 0.0f, 0.0f);
        m_bodies[id].hull = static_cast<int32_t>(hull);
        return id;
    }

    void XpbdSolver::PushContact(uint32_t a, uint32_t b, const Vec3& onA, const Vec3& onB, const Vec3& normal, XpbdStepStats& stats)
    {
        XpbdBody* b0 = BodyOf(m_bodies, a);
        XpbdBody* b1 = BodyOf(m_bodies, b);
        // A sleeping body is woken by an awake one pushing it more than 0.5 mm in a sub-step (about
        // 0.3 m/s at 10 sub-steps of 1/60 s); a lighter touch leaves it static.
        constexpr float kWakeDepth = 5e-4f;
        if (LengthSq(onA - onB) > kWakeDepth * kWakeDepth)
            for (auto [sleeper, other] : { std::pair{ b0, b1 }, std::pair{ b1, b0 } })
                if (sleeper && sleeper->asleep && Moves(other))
                {
                    sleeper->asleep = false;
                    sleeper->stillTime = 0.0f;
                }
        HullContact c;
        c.a = a;
        c.b = b;
        c.normal = normal;
        // Body-space anchors taken before the correction, so the velocity pass sees where the points moved with the bodies.
        c.localA = b0 ? QuatRotate(QuatConjugate(b0->rotation), onA - b0->position) : onA;
        c.localB = b1 ? QuatRotate(QuatConjugate(b1->rotation), onB - b1->position) : onB;
        ApplyPositional(b0, b1, b0 ? onA - b0->position : Vec3{}, b1 ? onB - b1->position : Vec3{}, onA - onB, 0.0f, c.lambda);
        m_hullContacts.push_back(c);
        // Not on capsules: their contact flag scales v and omega, and this contact already gets SolveHullFriction.
        for (auto [body, n] : { std::pair{ b0, normal }, std::pair{ b1, -normal } })
            if (body && body->hull >= 0)
            {
                body->contact = true;
                body->contactNormal = n;
            }
        ++stats.contacts;
    }

    void XpbdSolver::SolveHullFriction(float h)
    {
        const float mu = std::max(0.0f, m_settings.friction);
        for (const HullContact& c : m_hullContacts)
        {
            XpbdBody* b0 = BodyOf(m_bodies, c.a);
            XpbdBody* b1 = BodyOf(m_bodies, c.b);
            const Vec3 r0 = b0 ? QuatRotate(b0->rotation, c.localA) : Vec3{};
            const Vec3 r1 = b1 ? QuatRotate(b1->rotation, c.localB) : Vec3{};
            const auto pointVelocity = [](const XpbdBody* b, const Vec3& r)
            {
                return Moves(b) ? b->velocity + Cross(b->angularVelocity, r) : Vec3{};
            };
            const Vec3 v = pointVelocity(b0, r0) - pointVelocity(b1, r1);
            const Vec3 vt = v - c.normal * Dot(v, c.normal);
            const float speed = Length(vt);
            if (speed < 1e-9f)
                continue;
            const Vec3 t = vt * (1.0f / speed);
            const float w = PositionalW(b0, r0, t) + PositionalW(b1, r1, t);
            if (w <= 0.0f)
                continue;
            // Paper eq. 30 with the Coulomb bound on the impulse: |p| = min(mu |lambda| / h, |v_t| / w)
            // (the paper caps the velocity change by h mu |f_n|, which exceeds mu times the normal impulse when w < 1).
            const Vec3 p = t * -std::min(mu * std::fabs(c.lambda) / h, speed / w);
            if (Moves(b0))
            {
                b0->velocity += p * b0->invMass;
                b0->angularVelocity += InvInertiaWorld(b0, Cross(r0, p));
            }
            if (Moves(b1))
            {
                b1->velocity -= p * b1->invMass;
                b1->angularVelocity -= InvInertiaWorld(b1, Cross(r1, p));
            }
        }
    }

    void XpbdSolver::UpdateSleep(float dt, XpbdStepStats& stats)
    {
        if (m_settings.sleepTime <= 0.0f)
        {
            for (XpbdBody& b : m_bodies)
            {
                b.asleep = false;
                b.stillTime = 0.0f;
            }
            return;
        }
        WakeJointPartners(m_bodies, m_joints);
        for (XpbdBody& b : m_bodies)
        {
            if (!Moves(&b))
                continue;
            const float size = b.hull >= 0 ? m_hulls[b.hull].boundRadius : b.halfHeight + b.radius;
            const float speed = Length(b.velocity) + Length(b.angularVelocity) * size;
            b.stillTime = speed < m_settings.sleepSpeed ? b.stillTime + dt : 0.0f;
        }
        // Jointed bodies sleep together; a moving one wakes its sleeping partner. Repeated until nothing
        // changes, so the least still time spreads along a chain in any joint order.
        for (bool changed = true; changed;)
        {
            changed = false;
            for (const XpbdJoint& j : m_joints)
            {
                XpbdBody* b0 = BodyOf(m_bodies, j.body0);
                XpbdBody* b1 = BodyOf(m_bodies, j.body1);
                if (!b0 || !b1 || b0->invMass <= 0.0f || b1->invMass <= 0.0f || b0->stillTime == b1->stillTime)
                    continue;
                b0->stillTime = b1->stillTime = std::min(b0->stillTime, b1->stillTime);
                changed = true;
            }
        }
        for (const XpbdJoint& j : m_joints)
        {
            XpbdBody* b0 = BodyOf(m_bodies, j.body0);
            XpbdBody* b1 = BodyOf(m_bodies, j.body1);
            if (b0 && b1 && b0->invMass > 0.0f && b1->invMass > 0.0f && b0->stillTime == 0.0f)
                b0->asleep = b1->asleep = false;
        }
        for (XpbdBody& b : m_bodies)
        {
            if (b.invMass > 0.0f && b.stillTime >= m_settings.sleepTime)
            {
                b.asleep = true;
                b.velocity = {};
                b.angularVelocity = {};
            }
            stats.sleeping += b.asleep ? 1u : 0u;
        }
    }

    void XpbdSolver::FindHullPairs(XpbdStepStats& stats)
    {
        m_hullContacts.clear();
        m_hullPairs.clear();
        m_sweep.clear();
        // Hulls and capsules; capsule-capsule pairs are skipped, and without a hull there is no pair.
        if (std::none_of(m_bodies.begin(), m_bodies.end(), [](const XpbdBody& b) { return b.hull >= 0; }))
            return;
        for (uint32_t i = 0; i < m_bodies.size(); ++i)
            m_sweep.push_back(i);
        // Bounding sphere of the sub-step's motion, around the midpoint of the start and predicted centers.
        const auto bound = [&](uint32_t i, Vec3& center)
        {
            const XpbdBody& b = m_bodies[i];
            center = (b.prevPosition + b.position) * 0.5f;
            const float r = b.hull >= 0 ? m_hulls[b.hull].boundRadius : b.halfHeight + b.radius;
            return r + 0.5f * Length(b.position - b.prevPosition);
        };
        const auto lowX = [&](uint32_t i)
        {
            Vec3 c;
            const float r = bound(i, c);
            return c.x - r;
        };
        std::sort(m_sweep.begin(), m_sweep.end(), [&](uint32_t a, uint32_t b) { return lowX(a) < lowX(b); });
        for (size_t k = 0; k < m_sweep.size(); ++k)
        {
            Vec3 ck;
            const float rk = bound(m_sweep[k], ck);
            for (size_t l = k + 1; l < m_sweep.size(); ++l)
            {
                Vec3 cl;
                const float rl = bound(m_sweep[l], cl);
                if (cl.x - rl > ck.x + rk)
                    break;
                const XpbdBody& bk = m_bodies[m_sweep[k]];
                const XpbdBody& bl = m_bodies[m_sweep[l]];
                if ((!Moves(&bk) && !Moves(&bl)) || (bk.hull < 0 && bl.hull < 0))
                    continue;
                // A capsule is always the first of its pair.
                if (LengthSq(ck - cl) <= (rk + rl) * (rk + rl))
                    m_hullPairs.push_back(bl.hull < 0 ? std::pair{ m_sweep[l], m_sweep[k] } : std::pair{ m_sweep[k], m_sweep[l] });
            }
        }
        stats.hullPairs += static_cast<uint32_t>(m_hullPairs.size());
    }

    void XpbdSolver::SolveHullContacts(const TriangleBvh* bvh, XpbdStepStats& stats)
    {
        // Contacts are inequalities with compliance 0 (PushContact starts lambda at 0).
        if (m_settings.useGround)
        {
            for (uint32_t i = 0; i < m_bodies.size(); ++i)
            {
                if (m_bodies[i].hull < 0 || !Moves(&m_bodies[i]))
                    continue;
                for (const Vec3& v : m_hulls[m_bodies[i].hull].vertices)
                {
                    const Vec3 p = m_bodies[i].position + QuatRotate(m_bodies[i].rotation, v);
                    if (p.y < m_settings.groundY)
                        PushContact(i, XPBD_WORLD, p, { p.x, m_settings.groundY, p.z }, { 0.0f, 1.0f, 0.0f }, stats);
                }
            }
        }
        ConvexSide sa, sb;
        const auto setBody = [&](ConvexSide& s, uint32_t i)
        {
            const XpbdBody& b = m_bodies[i];
            s.body = i;
            s.kind = b.hull >= 0 ? ConvexSide::Kind::Hull : ConvexSide::Kind::Capsule;
            s.hull = b.hull >= 0 ? &m_hulls[b.hull] : nullptr;
            s.edges.clear();
            if (s.hull)
                s.edges = s.hull->edges;
            else if (b.halfHeight > 0.0f)
                s.edges.push_back({ 0u, 1u });
        };
        for (const auto& [a, b] : m_hullPairs)
        {
            setBody(sa, a);
            setBody(sb, b);
            SolveConvexPair(sa, sb, stats);
        }
        if (!bvh || m_candidateOffsets.empty())
            return;
        const size_t base = m_particles.size();
        const std::vector<CollisionTriangle>& tris = bvh->Triangles();
        sb.kind = ConvexSide::Kind::Triangle;
        sb.body = XPBD_WORLD;
        sb.hull = nullptr;
        sb.edges = { { 0u, 1u }, { 1u, 2u }, { 2u, 0u } };
        for (uint32_t i = 0; i < m_bodies.size(); ++i)
        {
            if (m_bodies[i].hull < 0)
                continue;   // capsules are solved against the triangles in SolveBodyCollisions
            setBody(sa, i);
            for (uint32_t k = m_candidateOffsets[base + i]; k < m_candidateOffsets[base + i + 1]; ++k)
            {
                const CollisionTriangle& t = tris[m_candidates[k]];
                const Vec3 n = Normalize(Cross(t.v1 - t.v0, t.v2 - t.v0));
                if (LengthSq(n) == 0.0f)
                    continue;
                sb.triangle = &t;
                sb.sideNormal = n * (Dot(m_bodies[i].prevPosition - t.v0, n) >= 0.0f ? 1.0f : -1.0f);
                SolveConvexPair(sa, sb, stats);
            }
        }
    }

    void XpbdSolver::SolveConvexPair(ConvexSide& sa, ConvexSide& sb, XpbdStepStats& stats)
    {
        // One push direction per pair: the axis with the least overlap (SAT over the face normals of
        // both sides, the cross products of their edge directions and, for a capsule, the directions
        // from the hull vertices to the segment). Face axes are preferred over edge axes of equal
        // overlap, and a triangle's own normal strongly, so resting faces and the inner edges of a
        // triangle mesh do not push sideways. No axis may push through a triangle. Every vertex of one
        // side inside the other (up to kOnFace outside, so equal boxes stacked edge on edge still
        // touch) is pushed along it to the other's extent; when an edge axis wins, the closest points
        // of the two supporting edges are pushed apart too.
        constexpr float kOnFace = 1e-4f;
        const std::vector<XpbdBody>& bodies = m_bodies;
        sa.Load(bodies);
        sb.Load(bodies);
        float bestScore = FLT_MAX;
        float best = 0.0f;
        Vec3 n{};
        int edgeA = -1;
        int edgeB = -1;
        bool separated = false;
        const auto tryAxis = [&](const Vec3& axis, float weight, int ea, int eb)
        {
            float loA, hiA, loB, hiB;
            sa.Extent(axis, loA, hiA);
            sb.Extent(axis, loB, hiB);
            const float overlap = hiB - loA;
            if (overlap <= 0.0f)
                separated = true;
            else if (overlap * weight < bestScore
                     && !(sb.kind == ConvexSide::Kind::Triangle && Dot(axis, sb.sideNormal) < -1e-3f))
            {
                bestScore = overlap * weight;
                best = overlap;
                n = axis;
                edgeA = ea;
                edgeB = eb;
            }
        };
        const float bFaceWeight = sb.kind == ConvexSide::Kind::Triangle ? 0.5f : 1.0f;
        for (const Vec3& axis : sb.normals)
            tryAxis(axis, bFaceWeight, -1, -1);
        for (const Vec3& axis : sa.normals)
            tryAxis(-axis, 1.0f, -1, -1);
        for (size_t i = 0; i < sa.edgeDirections.size() && !separated; ++i)
            for (size_t j = 0; j < sb.edgeDirections.size() && !separated; ++j)
            {
                const Vec3 c = Cross(sa.edgeDirections[i], sb.edgeDirections[j]);
                if (LengthSq(c) < 1e-6f)
                    continue;
                const Vec3 axis = Normalize(c);
                tryAxis(axis, 1.05f, static_cast<int>(i), static_cast<int>(j));
                tryAxis(-axis, 1.05f, static_cast<int>(i), static_cast<int>(j));
            }
        if (sa.kind == ConvexSide::Kind::Capsule)
            for (const Vec3& v : sb.vertices)
            {
                const Vec3 d = ClosestPointSegment(v, sa.vertices.front(), sa.vertices.back()) - v;
                if (LengthSq(d) > 1e-12f)
                    tryAxis(Normalize(d), 1.0f, -1, -1);
            }
        if (separated || bestScore == FLT_MAX)
            return;
        // A capsule crossing a hull with both segment ends outside it (a long capsule over a narrow box)
        // touches it with the part of its segment inside the hull grown by the radius: the ends of that
        // part, segment parameters t0..t1, stand for its vertices. The grown hull's edges are not
        // rounded, so beside a hull edge the capsule is pushed up to 0.41 radius early.
        float t0 = 0.0f;
        float t1 = 1.0f;
        if (sa.kind == ConvexSide::Kind::Capsule && sa.vertices.size() == 2 && sb.kind == ConvexSide::Kind::Hull)
        {
            const XpbdBody& hb = bodies[sb.body];
            const Quat inv = QuatConjugate(hb.rotation);
            const Vec3 l0 = QuatRotate(inv, sa.vertices[0] - hb.position);
            const Vec3 d = QuatRotate(inv, sa.vertices[1] - hb.position) - l0;
            for (const XpbdPlane& plane : sb.hull->planes)
            {
                // Grown by the radius only, so the clipped ends pass Contains (radius + kOnFace).
                const float room = plane.offset + sa.radius - Dot(plane.normal, l0);
                const float dn = Dot(plane.normal, d);
                if (std::fabs(dn) < 1e-9f)
                    t0 = room < 0.0f ? 2.0f : t0;
                else if (dn > 0.0f)
                    t1 = std::min(t1, room / dn);
                else
                    t0 = std::max(t0, room / dn);
            }
        }
        // Each push moves the bodies, so the sides are loaded again per vertex.
        float lo, hi;
        for (size_t k = 0; k < sa.vertices.size() && t0 <= t1; ++k)
        {
            sa.Load(bodies);
            sb.Load(bodies);
            const Vec3 p = sa.vertices.size() == 2 && sa.kind == ConvexSide::Kind::Capsule
                ? sa.vertices[0] + (sa.vertices[1] - sa.vertices[0]) * (k == 0 ? t0 : t1)
                : sa.vertices[k];
            if (!sb.Contains(bodies, p, sa.radius + kOnFace))
                continue;
            sb.Extent(n, lo, hi);
            const float depth = std::min(hi - (Dot(n, p) - sa.radius), sb.ExitDistance(bodies, p, n, sa.radius));
            const Vec3 onA = p - n * sa.radius;
            if (depth > 0.0f)
                PushContact(sa.body, sb.body, onA, onA + n * depth, n, stats);
        }
        for (size_t k = 0; k < sb.vertices.size(); ++k)
        {
            sa.Load(bodies);
            sb.Load(bodies);
            const Vec3 q = sb.vertices[k];
            if (!sa.Contains(bodies, q, kOnFace))
                continue;
            sa.Extent(n, lo, hi);
            const float depth = std::min(Dot(n, q) - lo, sa.ExitDistance(bodies, q, -n, 0.0f));
            if (depth > 0.0f)
                PushContact(sa.body, sb.body, q - n * depth, q, n, stats);
        }
        if (edgeA < 0)
            return;
        // Supporting edges: a's edge along the axis' first direction lowest along n, b's highest.
        sa.Load(bodies);
        sb.Load(bodies);
        const auto support = [](const ConvexSide& s, const Vec3& dir, const Vec3& axis, float sign, Vec3& e0, Vec3& e1)
        {
            float bestDot = -FLT_MAX;
            for (const auto& [i, j] : s.edges)
            {
                const Vec3& v0 = s.vertices[i];
                const Vec3& v1 = s.vertices[j];
                if (LengthSq(Cross(Normalize(v1 - v0), dir)) >= 1e-6f)
                    continue;
                const float d = sign * Dot(axis, v0 + v1);
                if (d > bestDot)
                {
                    bestDot = d;
                    e0 = v0;
                    e1 = v1;
                }
            }
            return bestDot > -FLT_MAX;
        };
        Vec3 a0, a1, b0, b1;
        if (!support(sa, sa.edgeDirections[edgeA], n, -1.0f, a0, a1) || !support(sb, sb.edgeDirections[edgeB], n, 1.0f, b0, b1))
            return;
        Vec3 pa, pb;
        ClosestPointsSegments(a0, a1, b0, b1, pa, pb);
        const float depth = std::min(Dot(n, pb - pa) + sa.radius, best);
        const Vec3 onA = pa - n * sa.radius;
        if (depth > 0.0f)
            PushContact(sa.body, sb.body, onA, onA + n * depth, n, stats);
    }

    namespace
    {
        std::string F(const char* label, double value)
        {
            std::ostringstream s;
            s << label << "=" << std::fixed << std::setprecision(4) << value;
            return s.str();
        }

        float LowestVertexY(const XpbdSolver& solver, uint32_t body)
        {
            const XpbdBody& b = solver.Bodies()[body];
            float lowest = FLT_MAX;
            for (const Vec3& v : solver.Hulls()[b.hull].vertices)
                lowest = std::min(lowest, b.position.y + QuatRotate(b.rotation, v).y);
            return lowest;
        }

        constexpr float kDt = 1.0f / 60.0f;
        constexpr float DEG = 3.14159265f / 180.0f;
    }

    void RunXpbdConvexSelfTest(const std::function<void(const std::string&, bool, const std::string&)>& check)
    {
        const Vec3 half{ 0.2f, 0.2f, 0.2f };

        // Box dropped tilted from y = 1: it never sinks into the ground and ends at rest on a face.
        {
            XpbdSolver solver;
            const uint32_t hull = solver.AddHull(MakeBoxHull(half));
            const Quat tilt = QuatMul(QuatFromAxisAngle({ 0.0f, 0.0f, 1.0f }, 30.0f * DEG), QuatFromAxisAngle({ 1.0f, 0.0f, 0.0f }, 20.0f * DEG));
            solver.AddHullBody({ 0.0f, 1.0f, 0.0f }, tilt, 1.0f, BoxInvInertia(1.0f, half), hull);
            float minLowest = FLT_MAX;
            for (int f = 0; f < 180; ++f)
            {
                solver.Step(kDt, nullptr);
                minLowest = std::min(minLowest, LowestVertexY(solver, 0));
            }
            const XpbdBody& b = solver.Bodies()[0];
            const float lowest = LowestVertexY(solver, 0);
            check("hull_ground", minLowest > -3e-3f && std::fabs(lowest) < 2e-3f && std::fabs(b.position.y - half.y) < 5e-3f && Length(b.velocity) < 0.05f,
                F("minLowest", minLowest) + " " + F("lowest", lowest) + " " + F("y", b.position.y) + " " + F("speed", Length(b.velocity)));
        }

        // Three boxes stacked with 1 mm gaps: the stack stands, no box sinks into the one below.
        {
            XpbdSolver solver;
            const uint32_t hull = solver.AddHull(MakeBoxHull(half));
            for (int i = 0; i < 3; ++i)
                solver.AddHullBody({ 0.0f, half.y + i * (2.0f * half.y + 1e-3f), 0.0f }, {}, 1.0f, BoxInvInertia(1.0f, half), hull);
            float minGap = FLT_MAX;
            uint32_t pairs = 0;
            for (int f = 0; f < 120; ++f)
            {
                pairs += solver.Step(kDt, nullptr).hullPairs;
                for (int i = 0; i < 2; ++i)
                    minGap = std::min(minGap, solver.Bodies()[i + 1].position.y - solver.Bodies()[i].position.y - 2.0f * half.y);
            }
            const Vec3 top = solver.Bodies()[2].position;
            const float drift = std::sqrt(top.x * top.x + top.z * top.z);
            check("hull_stack", minGap > -3e-3f && drift < 0.01f && std::fabs(top.y - 5.0f * half.y) < 0.01f && pairs > 0,
                F("minGap", minGap) + " " + F("drift", drift) + " " + F("topY", top.y) + " pairs=" + std::to_string(pairs));
        }

        // Small box dropped tilted onto a static box turned 45 deg (no ground): it rests on the top face y = 0.5.
        {
            XpbdSolver solver;
            XpbdSettings settings;
            settings.useGround = false;
            solver.SetSettings(settings);
            const uint32_t big = solver.AddHull(MakeBoxHull({ 1.0f, 0.5f, 1.0f }));
            const Vec3 smallHalf{ 0.1f, 0.1f, 0.1f };
            const uint32_t cube = solver.AddHull(MakeBoxHull(smallHalf));
            solver.AddHullBody({}, QuatFromAxisAngle({ 0.0f, 1.0f, 0.0f }, 45.0f * DEG), 0.0f, {}, big);
            solver.AddHullBody({ 0.1f, 1.0f, 0.05f }, QuatFromAxisAngle({ 1.0f, 0.0f, 0.0f }, 25.0f * DEG), 1.0f, BoxInvInertia(1.0f, smallHalf), cube);
            float minLowest = FLT_MAX;
            for (int f = 0; f < 120; ++f)
            {
                solver.Step(kDt, nullptr);
                minLowest = std::min(minLowest, LowestVertexY(solver, 1));
            }
            const XpbdBody& b = solver.Bodies()[1];
            check("hull_on_static", minLowest > 0.5f - 3e-3f && std::fabs(b.position.y - 0.6f) < 5e-3f && Length(b.velocity) < 0.05f && solver.Bodies()[0].position.y == 0.0f,
                F("minLowest", minLowest) + " " + F("y", b.position.y) + " " + F("speed", Length(b.velocity)));
        }

        // Boxes 2 m apart on the ground: the broad phase finds no pair.
        {
            XpbdSolver solver;
            const uint32_t hull = solver.AddHull(MakeBoxHull(half));
            for (int i = 0; i < 4; ++i)
                solver.AddHullBody({ 2.0f * i, half.y, 0.0f }, {}, 1.0f, BoxInvInertia(1.0f, half), hull);
            uint32_t pairs = 0;
            for (int f = 0; f < 30; ++f)
                pairs += solver.Step(kDt, nullptr).hullPairs;
            check("hull_broadphase", pairs == 0, "pairs=" + std::to_string(pairs));
        }

        // Edge on edge: a box turned 45 deg about x dropped onto a static box turned 45 deg about z (no
        // ground). No vertex of either enters the other until 0.2 m deep, so only the edge-edge contact
        // holds it at y = 2 * 0.2 sqrt(2) (it balances, symmetric).
        {
            XpbdSolver solver;
            XpbdSettings settings;
            settings.useGround = false;
            solver.SetSettings(settings);
            const uint32_t hull = solver.AddHull(MakeBoxHull(half));
            const float rest = 4.0f * half.y * 0.70710678f;
            solver.AddHullBody({}, QuatFromAxisAngle({ 0.0f, 0.0f, 1.0f }, 45.0f * DEG), 0.0f, {}, hull);
            solver.AddHullBody({ 0.0f, rest + 0.01f, 0.0f }, QuatFromAxisAngle({ 1.0f, 0.0f, 0.0f }, 45.0f * DEG), 1.0f, BoxInvInertia(1.0f, half), hull);
            float minY = FLT_MAX;
            uint32_t contacts = 0;
            for (int f = 0; f < 30; ++f)
            {
                contacts += solver.Step(kDt, nullptr).contacts;
                minY = std::min(minY, solver.Bodies()[1].position.y);
            }
            const float y = solver.Bodies()[1].position.y;
            check("hull_edge_edge", minY > rest - 3e-3f && std::fabs(y - rest) < 3e-3f && contacts > 0,
                F("minY", minY) + " " + F("y", y) + " " + F("rest", rest) + " contacts=" + std::to_string(contacts));
        }

        // Box dropped tilted onto a BVH plate at y = 1 (two triangles, ground far below): rests on a face on the plate.
        {
            std::vector<CollisionTriangle> tris{ { { -2.0f, 1.0f, -2.0f }, { -2.0f, 1.0f, 2.0f }, { 2.0f, 1.0f, 2.0f } },
                                                 { { -2.0f, 1.0f, -2.0f }, { 2.0f, 1.0f, 2.0f }, { 2.0f, 1.0f, -2.0f } } };
            TriangleBvh bvh;
            bvh.Build(tris);
            XpbdSolver solver;
            XpbdSettings settings;
            settings.groundY = -10.0f;
            solver.SetSettings(settings);
            const uint32_t hull = solver.AddHull(MakeBoxHull(half));
            const Quat tilt = QuatMul(QuatFromAxisAngle({ 0.0f, 0.0f, 1.0f }, 30.0f * DEG), QuatFromAxisAngle({ 1.0f, 0.0f, 0.0f }, 20.0f * DEG));
            solver.AddHullBody({ 0.1f, 2.0f, 0.1f }, tilt, 1.0f, BoxInvInertia(1.0f, half), hull);
            float minLowest = FLT_MAX;
            uint32_t candidates = 0;
            for (int f = 0; f < 180; ++f)
            {
                candidates += solver.Step(kDt, &bvh).candidates;
                minLowest = std::min(minLowest, LowestVertexY(solver, 0));
            }
            const XpbdBody& b = solver.Bodies()[0];
            const float lowest = LowestVertexY(solver, 0);
            check("hull_bvh", minLowest > 1.0f - 3e-3f && std::fabs(lowest - 1.0f) < 2e-3f && std::fabs(b.position.y - 1.0f - half.y) < 5e-3f
                  && Length(b.velocity) < 0.05f && candidates > 0,
                F("minLowest", minLowest) + " " + F("lowest", lowest) + " " + F("y", b.position.y) + " " + F("speed", Length(b.velocity))
                + " candidates=" + std::to_string(candidates));
        }

        // Capsule (r 0.05, half height 0.2) dropped tilted 20 deg onto a static box (top y = 0.5, no
        // ground): it never sinks in and ends lying on the top face.
        {
            XpbdSolver solver;
            XpbdSettings settings;
            settings.useGround = false;
            solver.SetSettings(settings);
            const uint32_t big = solver.AddHull(MakeBoxHull({ 1.0f, 0.5f, 1.0f }));
            solver.AddHullBody({}, {}, 0.0f, {}, big);
            const float rc = 0.05f;
            const float hh = 0.2f;
            const Quat alongX = QuatFromAxisAngle({ 0.0f, 0.0f, 1.0f }, -90.0f * DEG);
            solver.AddBody({ 0.2f, 1.0f, -0.1f }, QuatMul(QuatFromAxisAngle({ 0.0f, 0.0f, 1.0f }, 20.0f * DEG), alongX), 1.0f,
                           CapsuleInvInertia(1.0f, rc, hh), rc, hh);
            float minBottom = FLT_MAX;
            float end0 = 0.0f;
            float end1 = 0.0f;
            for (int f = 0; f < 120; ++f)
            {
                solver.Step(kDt, nullptr);
                const XpbdBody& b = solver.Bodies()[1];
                const Vec3 axis = QuatRotate(b.rotation, Vec3{ 0.0f, hh, 0.0f });
                end0 = b.position.y - axis.y - rc - 0.5f;
                end1 = b.position.y + axis.y - rc - 0.5f;
                minBottom = std::min(minBottom, std::min(end0, end1));
            }
            check("capsule_hull", minBottom > -3e-3f && std::fabs(end0) < 2e-3f && std::fabs(end1) < 2e-3f,
                F("minBottom", minBottom) + " " + F("end0", end0) + " " + F("end1", end1));
        }

        // A level capsule 2 m long laid across a static box 0.4 m wide (top y = 0.5, no ground), 1 cm
        // into it: both segment ends and all box vertices are outside the other, yet one step pushes it
        // out upwards (it keeps the push as velocity, 0.1 m up after the step without gravity).
        {
            XpbdSolver solver;
            XpbdSettings settings;
            settings.useGround = false;
            settings.gravity = {};
            solver.SetSettings(settings);
            solver.AddHullBody({}, {}, 0.0f, {}, solver.AddHull(MakeBoxHull({ 0.2f, 0.5f, 0.2f })));
            const float rc = 0.05f;
            solver.AddBody({ 0.0f, 0.54f, 0.0f }, QuatFromAxisAngle({ 0.0f, 0.0f, 1.0f }, -90.0f * DEG), 1.0f,
                           CapsuleInvInertia(1.0f, rc, 1.0f), rc, 1.0f);
            const XpbdStepStats st = solver.Step(kDt, nullptr);
            const float bottom = solver.Bodies()[1].position.y - rc - 0.5f;
            check("capsule_across_hull", st.contacts > 0 && bottom > -1e-3f,
                F("bottom", bottom) + " contacts=" + std::to_string(st.contacts));
        }

        // Sleep (0.5 s below 0.05 m/s): a box dropped onto the ground falls asleep and then does not
        // move or touch anything; a second box dropped onto it wakes it (about 1 mm push in the first
        // contact sub-step), and both sleep again later.
        {
            XpbdSolver solver;
            XpbdSettings settings;
            settings.sleepTime = 0.5f;
            solver.SetSettings(settings);
            const uint32_t hull = solver.AddHull(MakeBoxHull(half));
            solver.AddHullBody({ 0.0f, half.y + 0.3f, 0.0f }, {}, 1.0f, BoxInvInertia(1.0f, half), hull);
            for (int f = 0; f < 120; ++f)
                solver.Step(kDt, nullptr);
            const bool slept = solver.Bodies()[0].asleep;
            const Vec3 at = solver.Bodies()[0].position;
            uint32_t contacts = 0;
            uint32_t sleeping = 0;
            for (int f = 0; f < 30; ++f)
            {
                const XpbdStepStats st = solver.Step(kDt, nullptr);
                contacts += st.contacts;
                sleeping = st.sleeping;
            }
            const bool still = solver.Bodies()[0].position.x == at.x && solver.Bodies()[0].position.y == at.y && solver.Bodies()[0].position.z == at.z;
            check("sleep_rest", slept && still && contacts == 0 && sleeping == 1 && std::fabs(at.y - half.y) < 5e-3f,
                std::string("slept=") + (slept ? "1" : "0") + " still=" + (still ? "1" : "0") + " contacts=" + std::to_string(contacts)
                + " sleeping=" + std::to_string(sleeping) + " " + F("y", at.y));

            // 2 mm up (0.2 m/s at impact). Dropped from 2 cm or more, the box bounces up faster than it
            // landed and may tumble off, with or without sleep and edge axes: the vertex pushes are
            // sequential, so fixing one corner rotates the box and sinks the opposite one (measured 2026-12-10).
            solver.AddHullBody({ 0.0f, 3.0f * half.y + 2e-3f, 0.0f }, {}, 1.0f, BoxInvInertia(1.0f, half), hull);
            bool woke = false;
            float minGap = FLT_MAX;
            for (int f = 0; f < 180; ++f)
            {
                sleeping = solver.Step(kDt, nullptr).sleeping;
                woke = woke || !solver.Bodies()[0].asleep;
                minGap = std::min(minGap, solver.Bodies()[1].position.y - solver.Bodies()[0].position.y - 2.0f * half.y);
            }
            const Vec3 end1 = solver.Bodies()[1].position;
            // x1 / z1 are reported only: the landing slides the box several cm (same contact limit).
            check("sleep_wake", woke && minGap > -3e-3f && sleeping == 2 && std::fabs(end1.y - 3.0f * half.y) < 5e-3f,
                std::string("woke=") + (woke ? "1" : "0") + " " + F("minGap", minGap) + " " + F("x1", end1.x) + " " + F("y1", end1.y)
                + " " + F("z1", end1.z) + " sleeping=" + std::to_string(sleeping));
        }

        // Three capsules jointed end to end (joints added tail first, no gravity) fall asleep together;
        // a velocity set on the tail wakes the whole chain in the next step and drags the head along.
        {
            XpbdSolver solver;
            XpbdSettings settings;
            settings.useGround = false;
            settings.gravity = {};
            settings.sleepTime = 0.1f;
            solver.SetSettings(settings);
            const float rc = 0.05f;
            const float hh = 0.2f;
            const Quat alongX = QuatFromAxisAngle({ 0.0f, 0.0f, 1.0f }, -90.0f * DEG);
            for (int i = 0; i < 3; ++i)
                solver.AddBody({ i * 2.0f * hh, 2.0f, 0.0f }, alongX, 1.0f, CapsuleInvInertia(1.0f, rc, hh), rc, hh);
            solver.AddJoint(1, 2, { 3.0f * hh, 2.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, -1.0f, -1.0f);
            solver.AddJoint(0, 1, { hh, 2.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, -1.0f, -1.0f);
            uint32_t slept = 0;
            for (int f = 0; f < 12; ++f)
                slept = solver.Step(kDt, nullptr).sleeping;
            const float headX = solver.Bodies()[0].position.x;
            solver.Bodies()[2].velocity = { 1.0f, 0.0f, 0.0f };
            const uint32_t after = solver.Step(kDt, nullptr).sleeping;
            const float moved = solver.Bodies()[0].position.x - headX;
            check("sleep_joint_wake", slept == 3 && after == 0 && moved > 1e-3f,
                "slept=" + std::to_string(slept) + " after=" + std::to_string(after) + " " + F("headMoved", moved));
        }
    }
}
