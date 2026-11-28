#include "Gameplay/XpbdSolver.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <sstream>

namespace SasamiEngine::App::Gameplay
{
    using namespace Render::Anim;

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
    }

    void XpbdSolver::Clear()
    {
        m_particles.clear();
        m_distances.clear();
        m_candidateOffsets.clear();
        m_candidates.clear();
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
        if (!(dt > 0.0f) || m_particles.empty())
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
            for (XpbdDistanceConstraint& c : m_distances)
                c.lambda = 0.0f;

            m_candidateOffsets.clear();
            m_candidates.clear();
            if (useBvh)
            {
                m_candidateOffsets.reserve(m_particles.size() + 1);
                for (const XpbdParticle& p : m_particles)
                {
                    m_candidateOffsets.push_back(static_cast<uint32_t>(m_candidates.size()));
                    if (p.invMass <= 0.0f)
                        continue;
                    const Vec3 r{ p.radius, p.radius, p.radius };
                    m_query.clear();
                    bvh->QueryAabb(MinV(p.prev, p.position) - r, MaxV(p.prev, p.position) + r, m_query);
                    m_candidates.insert(m_candidates.end(), m_query.begin(), m_query.end());
                }
                m_candidateOffsets.push_back(static_cast<uint32_t>(m_candidates.size()));
                stats.candidates += static_cast<uint32_t>(m_candidates.size());
            }

            for (int it = 0; it < iterations; ++it)
            {
                SolveDistances(alphaScale);
                SolveCollisions(useBvh ? bvh : nullptr, stats);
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
            ++stats.subSteps;
        }

        for (const XpbdDistanceConstraint& c : m_distances)
        {
            if (c.restLength <= 0.0f)
                continue;
            const float len = Length(m_particles[c.a].position - m_particles[c.b].position);
            stats.maxStretch = std::max(stats.maxStretch, std::fabs(len - c.restLength) / c.restLength);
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

        return report.Finish();
    }
}
