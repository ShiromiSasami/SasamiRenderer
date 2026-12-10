#include "Gameplay/CapsuleCharacterController.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <sstream>

namespace SasamiEngine::inline Application::Gameplay
{
    using namespace Renderer::Anim;

    namespace
    {
        // Within this distance beyond the radius a walkable triangle still counts as ground.
        constexpr float SKIN = 0.01f;
        // Contacts with normal.y below this are ceilings; between it and the slope limit, walls.
        constexpr float CEILING_NORMAL_Y = -0.1f;
        constexpr uint32_t MAX_SUB_STEPS = 64;

        float Clamp01(float v) { return std::min(1.0f, std::max(0.0f, v)); }

        // Ericson 2005, 5.1.5.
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
            if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) {
                return a + ab * (d1 / (d1 - d3));
            }
            const Vec3 cp = p - c;
            const float d5 = Dot(ab, cp);
            const float d6 = Dot(ac, cp);
            if (d6 >= 0.0f && d5 <= d6) return c;
            const float vb = d5 * d2 - d1 * d6;
            if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) {
                return a + ac * (d2 / (d2 - d6));
            }
            const float va = d3 * d6 - d5 * d4;
            if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) {
                return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
            }
            const float denom = 1.0f / (va + vb + vc);
            return a + ab * (vb * denom) + ac * (vc * denom);
        }

        // Ericson 2005, 5.1.9. Returns the squared distance.
        float ClosestSegmentSegment(const Vec3& p1, const Vec3& q1, const Vec3& p2, const Vec3& q2,
                                    Vec3& c1, Vec3& c2)
        {
            const Vec3 d1 = q1 - p1;
            const Vec3 d2 = q2 - p2;
            const Vec3 r = p1 - p2;
            const float a = Dot(d1, d1);
            const float e = Dot(d2, d2);
            const float f = Dot(d2, r);
            float s = 0.0f;
            float t = 0.0f;
            if (a <= ANIM_EPS && e <= ANIM_EPS) {
                s = 0.0f;
                t = 0.0f;
            } else if (a <= ANIM_EPS) {
                t = Clamp01(f / e);
            } else {
                const float c = Dot(d1, r);
                if (e <= ANIM_EPS) {
                    s = Clamp01(-c / a);
                } else {
                    const float b = Dot(d1, d2);
                    const float denom = a * e - b * b;
                    s = denom != 0.0f ? Clamp01((b * f - c * e) / denom) : 0.0f;
                    t = (b * s + f) / e;
                    if (t < 0.0f) {
                        t = 0.0f;
                        s = Clamp01(-c / a);
                    } else if (t > 1.0f) {
                        t = 1.0f;
                        s = Clamp01((b - c) / a);
                    }
                }
            }
            c1 = p1 + d1 * s;
            c2 = p2 + d2 * t;
            return LengthSq(c1 - c2);
        }

        Vec3 Horizontal(const Vec3& v) { return { v.x, 0.0f, v.z }; }
    }

    float ClosestSegmentTriangle(const Vec3& a, const Vec3& b, const CollisionTriangle& tri,
                                 Vec3& outOnSegment, Vec3& outOnTriangle)
    {
        // Piercing: the endpoints lie on opposite sides of the plane and the crossing is inside.
        const Vec3 n = Cross(tri.v1 - tri.v0, tri.v2 - tri.v0);
        const float da = Dot(a - tri.v0, n);
        const float db = Dot(b - tri.v0, n);
        if ((da > 0.0f && db < 0.0f) || (da < 0.0f && db > 0.0f)) {
            const Vec3 p = a + (b - a) * (da / (da - db));
            const Vec3 q = ClosestPointTriangle(p, tri.v0, tri.v1, tri.v2);
            if (LengthSq(q - p) <= 1e-12f) {
                outOnSegment = p;
                outOnTriangle = p;
                return 0.0f;
            }
        }

        float best = 0.0f;
        bool have = false;
        auto consider = [&](const Vec3& s, const Vec3& t) {
            const float d2 = LengthSq(s - t);
            if (!have || d2 < best) {
                best = d2;
                have = true;
                outOnSegment = s;
                outOnTriangle = t;
            }
        };
        consider(a, ClosestPointTriangle(a, tri.v0, tri.v1, tri.v2));
        consider(b, ClosestPointTriangle(b, tri.v0, tri.v1, tri.v2));
        const Vec3* corners[3] = { &tri.v0, &tri.v1, &tri.v2 };
        for (int e = 0; e < 3; ++e) {
            Vec3 s;
            Vec3 t;
            ClosestSegmentSegment(a, b, *corners[e], *corners[(e + 1) % 3], s, t);
            consider(s, t);
        }
        return std::sqrt(best);
    }

    void CapsuleCharacterController::SetPosition(const Vec3& feet)
    {
        m_position = feet;
        m_velocity = {};
        m_verticalSpeed = 0.0f;
        m_grounded = false;
        m_groundNormal = { 0.0f, 1.0f, 0.0f };
    }

    void CapsuleCharacterController::Jump(float speed)
    {
        m_verticalSpeed = speed;
        m_grounded = false;
    }

    void CapsuleCharacterController::Resolve(const TriangleBvh& bvh, Vec3* rem, CapsuleMoveStats& stats)
    {
        const float r = m_settings.radius;
        const float top = std::max(m_settings.height - r, r);
        const float walkableY = std::cos(m_settings.maxSlopeDeg * ANIM_PI / 180.0f);
        const int iterations = std::max(1, m_settings.iterations);

        for (int iter = 0; iter < iterations; ++iter) {
            Vec3 a = m_position + Vec3{ 0.0f, r, 0.0f };
            Vec3 b = m_position + Vec3{ 0.0f, top, 0.0f };
            const float pad = r + SKIN;
            m_query.clear();
            bvh.QueryAabb(Vec3{ a.x - pad, a.y - pad, a.z - pad }, Vec3{ b.x + pad, b.y + pad, b.z + pad }, m_query);
            stats.candidates += static_cast<uint32_t>(m_query.size());

            bool pushed = false;
            for (uint32_t index : m_query) {
                const CollisionTriangle& tri = bvh.Triangles()[index];
                a = m_position + Vec3{ 0.0f, r, 0.0f };
                b = m_position + Vec3{ 0.0f, top, 0.0f };
                Vec3 s;
                Vec3 t;
                const float d = ClosestSegmentTriangle(a, b, tri, s, t);
                if (d >= r + SKIN) {
                    continue;
                }

                Vec3 n;
                float pen;
                if (d > 1e-6f) {
                    n = (s - t) * (1.0f / d);
                    pen = r - d;
                } else {
                    // The axis pierces the triangle: leave along the face normal side that needs less.
                    const Vec3 fn = Normalize(Cross(tri.v1 - tri.v0, tri.v2 - tri.v0), Vec3{ 0.0f, 1.0f, 0.0f });
                    const float sa = Dot(a - tri.v0, fn);
                    const float sb = Dot(b - tri.v0, fn);
                    const float penPos = r - std::min(sa, sb);
                    const float penNeg = r + std::max(sa, sb);
                    if (penPos <= penNeg) {
                        n = fn;
                        pen = penPos;
                    } else {
                        n = -fn;
                        pen = penNeg;
                    }
                }

                const bool walkable = n.y >= walkableY;
                if (walkable) {
                    m_grounded = true;
                    m_groundNormal = n;
                }
                if (pen <= 0.0f) {
                    continue;   // within the skin only: touching, nothing to push
                }

                if (walkable) {
                    // Straight up, so standing on a slope does not slide sideways.
                    m_position.y += pen / n.y;
                    if (rem && rem->y < 0.0f) {
                        rem->y = 0.0f;
                    }
                } else if (n.y >= CEILING_NORMAL_Y) {
                    // Wall or too steep: horizontal push only, so it cannot be climbed.
                    const Vec3 h = Normalize(Horizontal(n), Vec3{ 1.0f, 0.0f, 0.0f });
                    m_position += h * (pen / std::max(Dot(n, h), 0.3f));
                    if (rem) {
                        *rem -= h * std::min(Dot(*rem, h), 0.0f);
                    }
                } else {
                    m_position += n * pen;
                    if (m_verticalSpeed > 0.0f) {
                        m_verticalSpeed = 0.0f;
                    }
                    if (rem) {
                        *rem -= n * std::min(Dot(*rem, n), 0.0f);
                    }
                }
                ++stats.contacts;
                pushed = true;
            }
            if (!pushed) {
                break;
            }
        }
    }

    void CapsuleCharacterController::SlideMove(const TriangleBvh& bvh, Vec3 disp, CapsuleMoveStats& stats)
    {
        const float maxStep = std::max(m_settings.radius * 0.5f, 1e-3f);
        const float length = Length(disp);
        uint32_t count = static_cast<uint32_t>(std::ceil(length / maxStep));
        count = std::min(std::max(count, 1u), MAX_SUB_STEPS);
        Vec3 step = disp * (1.0f / static_cast<float>(count));
        for (uint32_t i = 0; i < count; ++i) {
            m_position += step;
            m_grounded = false;
            Resolve(bvh, &step, stats);
            ++stats.subSteps;
        }
    }

    CapsuleMoveStats CapsuleCharacterController::Move(const TriangleBvh& bvh, const Vec3& horizontalVelocity, float dt)
    {
        CapsuleMoveStats stats;
        if (dt <= 0.0f) {
            return stats;
        }
        const Vec3 start = m_position;
        const bool wasGrounded = m_grounded;

        if (!m_grounded) {
            m_verticalSpeed += m_settings.gravity * dt;
        } else if (m_verticalSpeed < 0.0f) {
            m_verticalSpeed = 0.0f;
        }

        const Vec3 wanted = Horizontal(horizontalVelocity) * dt;
        const float wantedLength = Length(wanted);
        const Vec3 wantedDir = Normalize(wanted);

        SlideMove(bvh, Vec3{ wanted.x, m_verticalSpeed * dt, wanted.z }, stats);

        // Step up: a grounded horizontal move that got blocked is retried one step higher.
        if (wasGrounded && m_verticalSpeed <= 0.0f && m_settings.stepHeight > 0.0f && wantedLength > 1e-6f) {
            const float progress = Dot(m_position - start, wantedDir);
            if (progress < 0.99f * wantedLength) {
                const Vec3 mainPosition = m_position;
                const bool mainGrounded = m_grounded;
                const Vec3 mainNormal = m_groundNormal;
                CapsuleMoveStats stepStats;

                m_position = start;
                SlideMove(bvh, Vec3{ 0.0f, m_settings.stepHeight, 0.0f }, stepStats);
                const float raised = m_position.y - start.y;
                // Forward by at least one radius: with only one frame of travel the lower sphere comes down on
                // the step's edge again, whose contact normal is too steep, and is pushed back off it.
                const float forward = std::max(wantedLength, m_settings.radius);
                SlideMove(bvh, wantedDir * forward, stepStats);
                SlideMove(bvh, Vec3{ 0.0f, -(raised + m_settings.snapDistance), 0.0f }, stepStats);
                const float stepProgress = Dot(m_position - start, wantedDir);

                stats.subSteps += stepStats.subSteps;
                stats.contacts += stepStats.contacts;
                stats.candidates += stepStats.candidates;
                // Only a climb counts: a blocked diagonal move into a wall would otherwise take the
                // one-radius "across" leg along the wall and move faster than asked.
                if (m_grounded && stepProgress > progress + 1e-4f && m_position.y > start.y + 1e-3f) {
                    stats.stepped = true;
                } else {
                    m_position = mainPosition;
                    m_grounded = mainGrounded;
                    m_groundNormal = mainNormal;
                }
            }
        }

        // Snap down to keep contact when walking down a slope or over a small drop.
        if (!m_grounded && wasGrounded && m_verticalSpeed <= 0.0f && m_settings.snapDistance > 0.0f) {
            const Vec3 beforeSnap = m_position;
            const Vec3 normalBefore = m_groundNormal;
            SlideMove(bvh, Vec3{ 0.0f, -m_settings.snapDistance, 0.0f }, stats);
            if (m_grounded) {
                stats.snapped = true;
            } else {
                m_position = beforeSnap;
                m_groundNormal = normalBefore;
            }
        }

        if (m_grounded && m_verticalSpeed < 0.0f) {
            m_verticalSpeed = 0.0f;
        }
        m_velocity = (m_position - start) * (1.0f / dt);
        return stats;
    }

    // ---------------------------------------------------------------- selftest

    namespace
    {
        class CapsuleReport
        {
        public:
            void Check(const char* name, bool pass, const std::string& detail)
            {
                ++m_total;
                if (pass) {
                    ++m_passed;
                }
                m_out << (pass ? "ok " : "FAIL ") << name << " " << detail << "\n";
            }

            std::string Finish()
            {
                m_out << "capsule selftest: " << m_passed << "/" << m_total << " passed\n";
                return m_out.str();
            }

        private:
            std::ostringstream m_out;
            int m_passed = 0;
            int m_total = 0;
        };

        std::string F(const char* label, float value)
        {
            std::ostringstream s;
            s << std::fixed << std::setprecision(4) << label << "=" << value;
            return s.str();
        }

        // Quad p0 p1 p2 p3 as two triangles.
        void AddQuad(std::vector<CollisionTriangle>& out, const Vec3& p0, const Vec3& p1, const Vec3& p2, const Vec3& p3)
        {
            out.push_back({ p0, p1, p2 });
            out.push_back({ p0, p2, p3 });
        }

        void AddGround(std::vector<CollisionTriangle>& out, float y = 0.0f, float half = 20.0f)
        {
            AddQuad(out, { -half, y, -half }, { -half, y, half }, { half, y, half }, { half, y, -half });
        }

        // Ramp rising along +x from x0 at y = 0 with the given angle, length along x, width along z.
        void AddRamp(std::vector<CollisionTriangle>& out, float x0, float angleDeg, float lengthX, float halfZ)
        {
            const float rise = std::tan(angleDeg * ANIM_PI / 180.0f) * lengthX;
            AddQuad(out, { x0, 0.0f, -halfZ }, { x0, 0.0f, halfZ }, { x0 + lengthX, rise, halfZ }, { x0 + lengthX, rise, -halfZ });
        }

        uint32_t NextRandom(uint32_t& state)
        {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            return state;
        }

        float RandomRange(uint32_t& state, float lo, float hi)
        {
            return lo + (hi - lo) * static_cast<float>(NextRandom(state) & 0xFFFFFF) / static_cast<float>(0xFFFFFF);
        }

        constexpr float DT = 1.0f / 60.0f;

        // Lets the capsule fall and settle for the given number of frames without moving.
        void Settle(CapsuleCharacterController& c, const TriangleBvh& bvh, int frames)
        {
            for (int i = 0; i < frames; ++i) {
                c.Move(bvh, {}, DT);
            }
        }
    }

    std::string RunCapsuleSelfTest()
    {
        CapsuleReport report;

        // Segment / triangle distance.
        {
            const CollisionTriangle tri{ { -1.0f, 0.0f, -1.0f }, { -1.0f, 0.0f, 1.0f }, { 1.0f, 0.0f, 0.0f } };
            Vec3 s;
            Vec3 t;
            const float above = ClosestSegmentTriangle({ 0.0f, 0.5f, 0.0f }, { 0.0f, 2.0f, 0.0f }, tri, s, t);
            const float pierce = ClosestSegmentTriangle({ 0.0f, -1.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, tri, s, t);
            const float side = ClosestSegmentTriangle({ 3.0f, -1.0f, 0.0f }, { 3.0f, 1.0f, 0.0f }, tri, s, t);
            report.Check("segtri", std::fabs(above - 0.5f) < 1e-5f && pierce == 0.0f && std::fabs(side - 2.0f) < 1e-5f,
                         F("above", above) + " " + F("pierce", pierce) + " " + F("side", side));
        }

        // BVH query against a linear scan.
        {
            uint32_t rng = 0x9E3779B9u;
            std::vector<CollisionTriangle> soup;
            for (int i = 0; i < 600; ++i) {
                const Vec3 c{ RandomRange(rng, -20.0f, 20.0f), RandomRange(rng, -5.0f, 5.0f), RandomRange(rng, -20.0f, 20.0f) };
                auto jitter = [&]() { return Vec3{ RandomRange(rng, -1.0f, 1.0f), RandomRange(rng, -1.0f, 1.0f), RandomRange(rng, -1.0f, 1.0f) }; };
                soup.push_back({ c + jitter(), c + jitter(), c + jitter() });
            }
            TriangleBvh bvh;
            bvh.Build(soup);
            int mismatch = 0;
            size_t hits = 0;
            std::vector<uint32_t> fast;
            std::vector<uint32_t> slow;
            for (int q = 0; q < 50; ++q) {
                const Vec3 c{ RandomRange(rng, -20.0f, 20.0f), RandomRange(rng, -5.0f, 5.0f), RandomRange(rng, -20.0f, 20.0f) };
                const Vec3 e{ RandomRange(rng, 0.1f, 4.0f), RandomRange(rng, 0.1f, 4.0f), RandomRange(rng, 0.1f, 4.0f) };
                fast.clear();
                slow.clear();
                bvh.QueryAabb(c - e, c + e, fast);
                bvh.QueryAabbBruteForce(c - e, c + e, slow);
                std::sort(fast.begin(), fast.end());
                std::sort(slow.begin(), slow.end());
                if (fast != slow) {
                    ++mismatch;
                }
                hits += slow.size();
            }
            std::ostringstream d;
            d << "tris=" << bvh.Stats().triangles << " nodes=" << bvh.Stats().nodes << " depth=" << bvh.Stats().depth
              << " hits=" << hits << " mismatch=" << mismatch;
            report.Check("bvh.query", mismatch == 0 && hits > 0 && bvh.Stats().triangles == 600, d.str());
        }

        // Flat ground: fall from 1 m and land.
        {
            std::vector<CollisionTriangle> tris;
            AddGround(tris);
            TriangleBvh bvh;
            bvh.Build(tris);
            CapsuleCharacterController c;
            c.SetPosition({ 0.0f, 1.0f, 0.0f });
            Settle(c, bvh, 120);
            const float y = c.Position().y;
            report.Check("flat.land", c.IsGrounded() && std::fabs(y) < 0.01f, F("y", y) + " grounded=" + (c.IsGrounded() ? "1" : "0"));

            // Walking keeps it grounded at the same height.
            bool always = true;
            for (int i = 0; i < 60; ++i) {
                c.Move(bvh, { 3.0f, 0.0f, 0.0f }, DT);
                always = always && c.IsGrounded();
            }
            report.Check("flat.walk", always && std::fabs(c.Position().y) < 0.01f && std::fabs(c.Position().x - 3.0f) < 0.02f,
                         F("x", c.Position().x) + " " + F("y", c.Position().y));
        }

        // Wall: moving diagonally into a wall at x = 2 slides along it.
        {
            std::vector<CollisionTriangle> tris;
            AddGround(tris);
            AddQuad(tris, { 2.0f, 0.0f, -20.0f }, { 2.0f, 3.0f, -20.0f }, { 2.0f, 3.0f, 20.0f }, { 2.0f, 0.0f, 20.0f });
            TriangleBvh bvh;
            bvh.Build(tris);
            CapsuleCharacterController c;
            c.SetPosition({ 0.0f, 0.0f, 0.0f });
            Settle(c, bvh, 5);
            const float speed = 4.0f / std::sqrt(2.0f);
            float maxX = -1e9f;
            int stepped = 0;
            for (int i = 0; i < 90; ++i) {
                stepped += c.Move(bvh, { speed, 0.0f, speed }, DT).stepped ? 1 : 0;
                maxX = std::max(maxX, c.Position().x);
            }
            // z: 1.5 s at 2.83 m/s along the wall is 4.24 m at most (less while still reaching the wall).
            const float limit = 2.0f - c.Settings().radius + 1e-3f;
            const float z = c.Position().z;
            report.Check("wall.slide", maxX <= limit && z > 2.5f && z < 4.3f && stepped == 0 && std::fabs(c.Position().y) < 0.01f,
                         F("maxX", maxX) + " " + F("limit", limit) + " " + F("z", z) + " stepped=" + std::to_string(stepped));
        }

        // Step of 0.2 m (stepHeight 0.3) is climbed, one of 0.5 m is not.
        for (int k = 0; k < 2; ++k) {
            const float h = k == 0 ? 0.2f : 0.5f;
            std::vector<CollisionTriangle> tris;
            AddGround(tris);
            AddQuad(tris, { 1.0f, h, -5.0f }, { 1.0f, h, 5.0f }, { 4.0f, h, 5.0f }, { 4.0f, h, -5.0f });
            AddQuad(tris, { 1.0f, 0.0f, -5.0f }, { 1.0f, 0.0f, 5.0f }, { 1.0f, h, 5.0f }, { 1.0f, h, -5.0f });
            TriangleBvh bvh;
            bvh.Build(tris);
            CapsuleCharacterController c;
            c.SetPosition({ 0.0f, 0.0f, 0.0f });
            Settle(c, bvh, 5);
            int stepped = 0;
            for (int i = 0; i < 90; ++i) {
                stepped += c.Move(bvh, { 2.0f, 0.0f, 0.0f }, DT).stepped ? 1 : 0;
            }
            const Vec3 p = c.Position();
            std::string detail = F("x", p.x) + " " + F("y", p.y) + " stepped=" + std::to_string(stepped);
            if (k == 0) {
                report.Check("step.up", c.IsGrounded() && std::fabs(p.y - h) < 0.01f && p.x > 2.0f && stepped > 0, detail);
            } else {
                report.Check("step.tooHigh", std::fabs(p.y) < 0.01f && p.x <= 1.0f - c.Settings().radius + 1e-3f && stepped == 0, detail);
            }
        }

        // Slopes: 30 deg is walked up, 60 deg (limit 45) is not.
        for (int k = 0; k < 2; ++k) {
            const float angle = k == 0 ? 30.0f : 60.0f;
            std::vector<CollisionTriangle> tris;
            AddGround(tris);
            AddRamp(tris, 1.0f, angle, 6.0f, 5.0f);
            TriangleBvh bvh;
            bvh.Build(tris);
            CapsuleCharacterController c;
            c.SetPosition({ 0.0f, 0.0f, 0.0f });
            Settle(c, bvh, 5);
            for (int i = 0; i < 120; ++i) {
                c.Move(bvh, { 2.0f, 0.0f, 0.0f }, DT);
            }
            const Vec3 p = c.Position();
            const std::string detail = F("x", p.x) + " " + F("y", p.y);
            if (k == 0) {
                report.Check("slope.30", c.IsGrounded() && p.y > 0.8f, detail);
            } else {
                report.Check("slope.60", p.y < 0.05f && p.x < 1.0f, detail);
            }
        }

        // Snap: walking down a 20 deg slope stays grounded with snap, loses contact without it.
        for (int k = 0; k < 2; ++k) {
            std::vector<CollisionTriangle> tris;
            const float drop = std::tan(20.0f * ANIM_PI / 180.0f) * 20.0f;
            AddQuad(tris, { -2.0f, 0.0f, -5.0f }, { -2.0f, 0.0f, 5.0f }, { 18.0f, -drop, 5.0f }, { 18.0f, -drop, -5.0f });
            TriangleBvh bvh;
            bvh.Build(tris);
            CapsuleCharacterController c;
            CapsuleControllerSettings settings;
            settings.snapDistance = k == 0 ? 0.2f : 0.0f;
            c.SetSettings(settings);
            c.SetPosition({ 0.0f, 0.5f, 0.0f });
            Settle(c, bvh, 60);
            const bool settled = c.IsGrounded();
            int airborne = 0;
            int snapped = 0;
            for (int i = 0; i < 60; ++i) {
                snapped += c.Move(bvh, { 4.0f, 0.0f, 0.0f }, DT).snapped ? 1 : 0;
                airborne += c.IsGrounded() ? 0 : 1;
            }
            std::string detail = std::string("settled=") + (settled ? "1" : "0") + " airborne=" + std::to_string(airborne)
                + " snapped=" + std::to_string(snapped) + " " + F("x", c.Position().x);
            if (k == 0) {
                report.Check("snap.on", settled && airborne == 0 && snapped > 0, detail);
            } else {
                report.Check("snap.off", settled && airborne > 0, detail);
            }
        }

        // Ceiling: a jump under a ceiling at 2.5 m stops the head there, then lands.
        {
            std::vector<CollisionTriangle> tris;
            AddGround(tris);
            AddGround(tris, 2.5f, 5.0f);
            TriangleBvh bvh;
            bvh.Build(tris);
            CapsuleCharacterController c;
            c.SetPosition({ 0.0f, 0.0f, 0.0f });
            Settle(c, bvh, 5);
            c.Jump(6.0f);
            float maxY = 0.0f;
            for (int i = 0; i < 120; ++i) {
                c.Move(bvh, {}, DT);
                maxY = std::max(maxY, c.Position().y);
            }
            const float limit = 2.5f - c.Settings().height + 1e-3f;
            report.Check("ceiling", maxY <= limit && maxY > limit - 0.05f && c.IsGrounded() && std::fabs(c.Position().y) < 0.01f,
                         F("maxY", maxY) + " " + F("limit", limit) + " " + F("y", c.Position().y));
        }

        return report.Finish();
    }
}
