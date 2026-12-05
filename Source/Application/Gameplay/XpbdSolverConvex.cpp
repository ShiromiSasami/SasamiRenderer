#include "Gameplay/XpbdSolver.h"
#include "Gameplay/XpbdSolverInternal.h"

#include <algorithm>
#include <cassert>
#include <cfloat>
#include <cmath>
#include <iomanip>
#include <sstream>

// Convex hull bodies of XpbdSolver: ground and hull-hull contacts (vertex-face), broad phase, box helpers.
namespace SasamiEngine::Application::Gameplay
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
        HullContact c;
        c.a = a;
        c.b = b;
        c.normal = normal;
        // Body-space anchors taken before the correction, so the velocity pass sees where the points moved with the bodies.
        c.localA = b0 ? QuatRotate(QuatConjugate(b0->rotation), onA - b0->position) : onA;
        c.localB = b1 ? QuatRotate(QuatConjugate(b1->rotation), onB - b1->position) : onB;
        ApplyPositional(b0, b1, b0 ? onA - b0->position : Vec3{}, b1 ? onB - b1->position : Vec3{}, onA - onB, 0.0f, c.lambda);
        m_hullContacts.push_back(c);
        for (auto [body, n] : { std::pair{ b0, normal }, std::pair{ b1, -normal } })
            if (body)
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
                return b && b->invMass > 0.0f ? b->velocity + Cross(b->angularVelocity, r) : Vec3{};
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
            if (b0 && b0->invMass > 0.0f)
            {
                b0->velocity += p * b0->invMass;
                b0->angularVelocity += InvInertiaWorld(b0, Cross(r0, p));
            }
            if (b1 && b1->invMass > 0.0f)
            {
                b1->velocity -= p * b1->invMass;
                b1->angularVelocity -= InvInertiaWorld(b1, Cross(r1, p));
            }
        }
    }

    void XpbdSolver::FindHullPairs(XpbdStepStats& stats)
    {
        m_hullContacts.clear();
        m_hullPairs.clear();
        m_sweep.clear();
        for (uint32_t i = 0; i < m_bodies.size(); ++i)
            if (m_bodies[i].hull >= 0)
                m_sweep.push_back(i);
        // Bounding sphere of the sub-step's motion, around the midpoint of the start and predicted centers.
        const auto bound = [&](uint32_t i, Vec3& center)
        {
            const XpbdBody& b = m_bodies[i];
            center = (b.prevPosition + b.position) * 0.5f;
            return m_hulls[b.hull].boundRadius + 0.5f * Length(b.position - b.prevPosition);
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
                if (m_bodies[m_sweep[k]].invMass <= 0.0f && m_bodies[m_sweep[l]].invMass <= 0.0f)
                    continue;
                if (LengthSq(ck - cl) <= (rk + rl) * (rk + rl))
                    m_hullPairs.push_back({ m_sweep[k], m_sweep[l] });
            }
        }
        stats.hullPairs += static_cast<uint32_t>(m_hullPairs.size());
    }

    void XpbdSolver::SolveHullContacts(XpbdStepStats& stats)
    {
        // Contacts are inequalities with compliance 0 (PushContact starts lambda at 0).
        if (m_settings.useGround)
        {
            for (uint32_t i = 0; i < m_bodies.size(); ++i)
            {
                if (m_bodies[i].hull < 0 || m_bodies[i].invMass <= 0.0f)
                    continue;
                for (const Vec3& v : m_hulls[m_bodies[i].hull].vertices)
                {
                    const Vec3 p = m_bodies[i].position + QuatRotate(m_bodies[i].rotation, v);
                    if (p.y < m_settings.groundY)
                        PushContact(i, XPBD_WORLD, p, { p.x, m_settings.groundY, p.z }, { 0.0f, 1.0f, 0.0f }, stats);
                }
            }
        }
        // One push direction per pair: the face normal (of either hull) with the least overlap (SAT
        // over face axes only). Every vertex of one hull inside the other (up to kOnFace outside a
        // plane, so equal boxes stacked edge on edge still touch) is pushed along it to the other's
        // extent. Choosing per vertex instead is ambiguous at such an edge and lets the box sink.
        constexpr float kOnFace = 1e-4f;
        const auto worldVertex = [&](uint32_t i, const Vec3& v) { return m_bodies[i].position + QuatRotate(m_bodies[i].rotation, v); };
        const auto extent = [&](uint32_t i, const Vec3& n, float& lo, float& hi)
        {
            lo = FLT_MAX;
            hi = -FLT_MAX;
            for (const Vec3& v : m_hulls[m_bodies[i].hull].vertices)
            {
                const float d = Dot(n, worldVertex(i, v));
                lo = std::min(lo, d);
                hi = std::max(hi, d);
            }
        };
        const auto inside = [&](uint32_t i, const Vec3& p)
        {
            const Vec3 local = QuatRotate(QuatConjugate(m_bodies[i].rotation), p - m_bodies[i].position);
            for (const XpbdPlane& plane : m_hulls[m_bodies[i].hull].planes)
                if (Dot(plane.normal, local) - plane.offset >= kOnFace)
                    return false;
            return true;
        };
        for (const auto& [a, b] : m_hullPairs)
        {
            float best = FLT_MAX;
            Vec3 n{};
            const auto tryAxis = [&](const Vec3& axis)
            {
                float loA, hiA, loB, hiB;
                extent(a, axis, loA, hiA);
                extent(b, axis, loB, hiB);
                if (hiB - loA < best)
                {
                    best = hiB - loA;
                    n = axis;
                }
            };
            for (const XpbdPlane& plane : m_hulls[m_bodies[b].hull].planes)
                tryAxis(QuatRotate(m_bodies[b].rotation, plane.normal));
            for (const XpbdPlane& plane : m_hulls[m_bodies[a].hull].planes)
                tryAxis(-QuatRotate(m_bodies[a].rotation, plane.normal));
            if (best <= 0.0f)
                continue;   // separated along a face axis
            // Each push moves the bodies, so the extents are taken again per vertex.
            float lo, hi;
            for (const Vec3& v : m_hulls[m_bodies[a].hull].vertices)
            {
                const Vec3 p = worldVertex(a, v);
                extent(b, n, lo, hi);
                const float depth = hi - Dot(n, p);
                if (depth > 0.0f && inside(b, p))
                    PushContact(a, b, p, p + n * depth, n, stats);
            }
            for (const Vec3& v : m_hulls[m_bodies[b].hull].vertices)
            {
                const Vec3 q = worldVertex(b, v);
                extent(a, n, lo, hi);
                const float depth = Dot(n, q) - lo;
                if (depth > 0.0f && inside(a, q))
                    PushContact(a, b, q - n * depth, q, n, stats);
            }
        }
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
    }
}
