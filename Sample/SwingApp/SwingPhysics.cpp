#include "SwingPhysics.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace SasamiEngine::Sample::Swing
{

    bool StepBody(const Vec3& position, Vec3& velocity, const Vec3& accel, const WireState& wire,
                  const SwingSettings& settings, float dt, Vec3& outDisplacement)
    {
        outDisplacement = {};
        if (dt <= 0.0f) {
            return false;
        }
        velocity += (Vec3{ 0.0f, settings.gravity, 0.0f } + accel) * dt;
        velocity = velocity * std::exp(-settings.airDrag * dt);
        Vec3 predicted = position + velocity * dt;
        outDisplacement = velocity * dt;
        if (!wire.attached) {
            return false;
        }
        // Already taut: the outward part of this step's velocity (gravity, steering) goes into the wire.
        const Vec3 startOffset = position - wire.anchor;
        const float startDistance = Length(startOffset);
        const bool tautAtStart = startDistance >= wire.length * (1.0f - 1e-4f) && startDistance > 1e-6f;
        if (tautAtStart) {
            const Vec3 outward = startOffset * (1.0f / startDistance);
            const float radialSpeed = Dot(velocity, outward);
            if (radialSpeed > 0.0f) {
                velocity -= outward * radialSpeed;
                predicted = position + velocity * dt;
            }
        }
        const Vec3 offset = predicted - wire.anchor;
        const float distance = Length(offset);
        if (distance <= wire.length || distance < 1e-6f) {
            outDisplacement = velocity * dt;
            return tautAtStart;
        }
        const Vec3 outward = offset * (1.0f / distance);
        predicted = wire.anchor + outward * wire.length;
        outDisplacement = predicted - position;
        const float radialSpeed = Dot(velocity, outward);
        if (radialSpeed > 0.0f) {
            const Vec3 tangent = velocity - outward * radialSpeed;
            if (tautAtStart) {
                // Moving along the sphere only turned the velocity off its tangent plane: turn it back
                // keeping the speed. Dropping that part instead lost speed by cos(speed * dt / length)
                // every step (about 17 % of a 60 degree swing's height in 10 s at 120 Hz).
                velocity = Normalize(tangent) * Length(velocity);
            } else {
                velocity = tangent;   // the wire just went taut: the outward speed is lost (inelastic jerk)
            }
        }
        return true;
    }

    Vec3 SteeringAccel(const Vec3& bodyCenter, const Vec3& stickWorld, const WireState& wire,
                       const SwingSettings& settings)
    {
        if (!wire.attached) {
            return Vec3{ stickWorld.x, 0.0f, stickWorld.z } * settings.airAccel;
        }
        const Vec3 along = Normalize(wire.anchor - bodyCenter);
        return (stickWorld - along * Dot(stickWorld, along)) * settings.pumpAccel;
    }

    bool RayBox(const Vec3& origin, const Vec3& dir, const Vec3& lo, const Vec3& hi, float maxT, float& outT,
                Vec3& outNormal)
    {
        const float o[3] = { origin.x, origin.y, origin.z };
        const float d[3] = { dir.x, dir.y, dir.z };
        const float l[3] = { lo.x, lo.y, lo.z };
        const float h[3] = { hi.x, hi.y, hi.z };
        float tEnter = 0.0f;
        float tExit = maxT;
        int enterAxis = -1;
        float enterSign = 0.0f;
        for (int axis = 0; axis < 3; ++axis) {
            if (std::fabs(d[axis]) < 1e-12f) {
                if (o[axis] < l[axis] || o[axis] > h[axis]) {
                    return false;
                }
                continue;
            }
            const float inv = 1.0f / d[axis];
            float t0 = (l[axis] - o[axis]) * inv;
            float t1 = (h[axis] - o[axis]) * inv;
            // Entering through the low face means travelling +axis, so that face's normal is -axis.
            float sign = -1.0f;
            if (t0 > t1) {
                std::swap(t0, t1);
                sign = 1.0f;
            }
            if (t0 > tEnter) {
                tEnter = t0;
                enterAxis = axis;
                enterSign = sign;
            }
            tExit = std::min(tExit, t1);
            if (tEnter > tExit) {
                return false;
            }
        }
        outT = tEnter;
        outNormal = Vec3{};
        if (enterAxis == 0) outNormal.x = enterSign;
        if (enterAxis == 1) outNormal.y = enterSign;
        if (enterAxis == 2) outNormal.z = enterSign;
        return true;
    }

    namespace
    {
        struct Report
        {
            std::string text;
            int failed = 0;
            int checks = 0;

            void Check(const char* name, bool ok, const char* detailFormat, double a, double b)
            {
                ++checks;
                failed += ok ? 0 : 1;
                char detail[160];
                std::snprintf(detail, sizeof(detail), detailFormat, a, b);
                // One line: the debug pipe reads a reply up to the first newline.
                text += std::string(" | ") + (ok ? "ok " : "NG ") + name + " " + detail;
            }
        };

        constexpr float PI = 3.14159265358979f;

        Vec3 HangingAt(const Vec3& anchor, float length, float angleRad)
        {
            return anchor + Vec3{ length * std::sin(angleRad), -length * std::cos(angleRad), 0.0f };
        }
    }

    std::string RunSwingSelfTest()
    {
        Report report;
        SwingSettings settings;
        settings.airDrag = 0.0f;
        const Vec3 anchor{ 0.0f, 10.0f, 0.0f };
        const Vec3 noAccel{};
        Vec3 move{};

        // Small swing: period 2 pi sqrt(L / g) (5 degrees adds 0.05 %).
        {
            const float length = 5.0f;
            const float dt = 1.0f / 240.0f;
            WireState wire{ true, anchor, length };
            Vec3 p = HangingAt(anchor, length, 5.0f * PI / 180.0f);
            Vec3 v{};
            float time = 0.0f;
            float firstCross = -1.0f;
            float lastCross = -1.0f;
            int crossings = 0;
            for (int i = 0; i < 240 * 16; ++i) {
                const float previousX = p.x;
                StepBody(p, v, noAccel, wire, settings, dt, move);
                p += move;
                time += dt;
                if (previousX > 0.0f && p.x <= 0.0f) {
                    const float t = time - dt * p.x / (p.x - previousX);
                    if (firstCross < 0.0f) {
                        firstCross = t;
                    }
                    lastCross = t;
                    ++crossings;
                }
            }
            const float expected = 2.0f * PI * std::sqrt(length / -settings.gravity);
            const float measured = crossings > 1 ? (lastCross - firstCross) / static_cast<float>(crossings - 1) : 0.0f;
            report.Check("pendulum_period", std::fabs(measured - expected) < 0.01f * expected,
                         "measured=%.4f expected=%.4f", measured, expected);
        }

        // 60 degree swing: never longer than the wire, and the height comes back (no energy pumped or lost).
        {
            const float length = 5.0f;
            const float dt = 1.0f / 120.0f;
            WireState wire{ true, anchor, length };
            Vec3 p = HangingAt(anchor, length, 60.0f * PI / 180.0f);
            const float startY = p.y;
            Vec3 v{};
            float maxStretch = 0.0f;
            float lastPeakY = -1e9f;
            float previousVx = 0.0f;
            for (int i = 0; i < 120 * 10; ++i) {
                StepBody(p, v, noAccel, wire, settings, dt, move);
                p += move;
                maxStretch = std::max(maxStretch, Length(p - anchor) - length);
                if ((previousVx < 0.0f) != (v.x < 0.0f) && i > 0) {
                    lastPeakY = p.y;   // the swing turns around: a peak
                }
                previousVx = v.x;
            }
            report.Check("wire_length_bound", maxStretch < 1e-4f, "maxStretch=%.6f limit=%.6f", maxStretch, 1e-4);
            const float drop = length * (1.0f - std::cos(60.0f * PI / 180.0f));
            report.Check("energy_kept", std::fabs(lastPeakY - startY) < 0.05f * drop, "peakY=%.4f startY=%.4f",
                         lastPeakY, startY);
        }

        // Release: the step after detaching only adds gravity to the swing's velocity.
        {
            const float length = 5.0f;
            const float dt = 1.0f / 120.0f;
            WireState wire{ true, anchor, length };
            Vec3 p = HangingAt(anchor, length, 60.0f * PI / 180.0f);
            Vec3 v{};
            for (int i = 0; i < 120; ++i) {
                StepBody(p, v, noAccel, wire, settings, dt, move);
                p += move;
            }
            const Vec3 before = v;
            wire.attached = false;
            StepBody(p, v, noAccel, wire, settings, dt, move);
            const Vec3 expected = before + Vec3{ 0.0f, settings.gravity * dt, 0.0f };
            report.Check("release_keeps_velocity", Length(v - expected) < 1e-5f && Length(before) > 3.0f,
                         "error=%.7f speed=%.3f", Length(v - expected), Length(before));
        }

        // Slack wire: inside its length the body flies as without it.
        {
            const float dt = 1.0f / 120.0f;
            WireState wire{ true, anchor, 10.0f };
            Vec3 p = anchor + Vec3{ 0.0f, -3.0f, 0.0f };
            Vec3 v{ 2.0f, 1.0f, 0.0f };
            Vec3 freeP = p;
            Vec3 freeV = v;
            WireState none{};
            bool taut = false;
            for (int i = 0; i < 24; ++i) {
                taut = StepBody(p, v, noAccel, wire, settings, dt, move) || taut;
                p += move;
                StepBody(freeP, freeV, noAccel, none, settings, dt, move);
                freeP += move;
            }
            report.Check("slack_is_ballistic", !taut && Length(p - freeP) < 1e-6f, "error=%.7f taut=%.0f",
                         Length(p - freeP), taut ? 1.0 : 0.0);
        }

        // Reeling in 2 m from rest straight below lifts the body by about that much.
        {
            const float dt = 1.0f / 120.0f;
            WireState wire{ true, anchor, 5.0f };
            Vec3 p = anchor + Vec3{ 0.0f, -5.0f, 0.0f };
            Vec3 v{};
            for (int i = 0; i < 30; ++i) {
                wire.length = std::max(settings.minWireLength, wire.length - settings.reelSpeed * dt);
                StepBody(p, v, noAccel, wire, settings, dt, move);
                p += move;
            }
            const float distance = Length(p - anchor);
            report.Check("reel_in_lifts", distance <= wire.length + 1e-4f && p.y > anchor.y - 3.1f,
                         "distance=%.4f y=%.4f", distance, p.y);
        }

        // Steering while attached has no part along the wire.
        {
            WireState wire{ true, anchor, 5.0f };
            const Vec3 body = anchor + Vec3{ 3.0f, -4.0f, 0.0f };
            const Vec3 a = SteeringAccel(body, Vec3{ 1.0f, 0.0f, 0.0f }, wire, settings);
            const float along = Dot(a, Normalize(anchor - body));
            report.Check("pump_across_wire", std::fabs(along) < 1e-4f && Length(a) > 0.5f * settings.pumpAccel,
                         "along=%.6f length=%.4f", along, Length(a));
        }

        // Ray against a box: front face hit with its normal, a miss, origin inside, box behind.
        {
            const Vec3 lo{ -1.0f, -1.0f, -1.0f };
            const Vec3 hi{ 1.0f, 1.0f, 1.0f };
            float t = 0.0f;
            Vec3 n{};
            const bool hit = RayBox({ 0.0f, 0.5f, -10.0f }, { 0.0f, 0.0f, 1.0f }, lo, hi, 100.0f, t, n);
            report.Check("raybox_hit", hit && std::fabs(t - 9.0f) < 1e-5f && n.z == -1.0f, "t=%.5f nz=%.1f", t, n.z);
            const bool miss = RayBox({ 0.0f, 0.5f, -10.0f }, { 1.0f, 0.0f, 0.0f }, lo, hi, 100.0f, t, n);
            const bool inside = RayBox({ 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, lo, hi, 100.0f, t, n) && t == 0.0f;
            const bool behind = RayBox({ 0.0f, 0.0f, 5.0f }, { 0.0f, 0.0f, 1.0f }, lo, hi, 100.0f, t, n);
            const bool tooFar = RayBox({ 0.0f, 0.5f, -10.0f }, { 0.0f, 0.0f, 1.0f }, lo, hi, 8.0f, t, n);
            report.Check("raybox_miss_inside_behind", !miss && inside && !behind && !tooFar, "miss=%.0f behind=%.0f",
                         miss ? 1.0 : 0.0, behind ? 1.0 : 0.0);
        }

        char head[64];
        std::snprintf(head, sizeof(head), "%s checks=%d failed=%d", report.failed == 0 ? "OK" : "ERR",
                      report.checks, report.failed);
        return head + report.text;
    }
}
