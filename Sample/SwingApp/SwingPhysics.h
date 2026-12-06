#pragma once
#include "Gameplay/TriangleBvh.h"

#include <string>
#include <vector>

// Wire swing of the SwingApp body, kept free of the engine so the selftest can drive it alone.
// The body is one particle (its centre of mass). The wire is an inequality distance constraint:
// slack while shorter than its length, projected back onto the sphere around the anchor when longer
// (Jakobsen 2001, "Advanced Character Physics", constraint projection; the same as an XPBD distance
// constraint with zero compliance that only acts when stretched). The position correction is kept out of
// the velocity: while taut, the outward part of gravity and steering is removed and, after the move, the
// velocity is turned back into the tangent plane keeping its speed. Taking the velocity from the projected
// position, as PBD does, lost about 20 % of a 60 degree swing's height in 10 s at 120 Hz. Reeling in moves
// the body inward without giving it inward speed (angular momentum is not conserved).
// Not handled: the wire wrapping around geometry, wire mass or stretch.
namespace SasamiEngine::Sample::Swing
{
    using Application::Gameplay::Vec3;

    struct SwingSettings
    {
        float gravity = -9.81f;
        float airDrag = 0.05f;        // 1/s, linear: v *= exp(-airDrag * dt)
        float airAccel = 4.0f;        // m/s^2 of steering from the stick while free in the air
        float pumpAccel = 7.0f;       // m/s^2 of the stick across the wire while swinging
        float reelSpeed = 8.0f;       // m/s while reeling in or out
        float minWireLength = 1.5f;
        float maxWireLength = 45.0f;  // the farthest point the wire can be shot to (from the body centre)
    };

    struct WireState
    {
        bool attached = false;
        Vec3 anchor{};
        float length = 0.0f;
    };

    // One step of the body: gravity + accel and drag (semi-implicit Euler), then the predicted position
    // position + velocity * dt is projected inside the wire and the outward part of velocity is removed.
    // outDisplacement is the move to make this step (projected - position); the caller makes it through its
    // collision. Returns true when the wire was taut.
    bool StepBody(const Vec3& position, Vec3& velocity, const Vec3& accel, const WireState& wire,
                  const SwingSettings& settings, float dt, Vec3& outDisplacement);

    // Acceleration the stick gives: across the wire while attached (no part along it), horizontal otherwise.
    // stickWorld is the camera relative stick already turned into a world direction (length <= 1).
    Vec3 SteeringAccel(const Vec3& bodyCenter, const Vec3& stickWorld, const WireState& wire,
                       const SwingSettings& settings);

    // Entry and exit point of the ray against an axis-aligned box [lo, hi] (slab test). False when missed or
    // when the box is behind the origin. outT is the first hit along dir (0 when the origin is inside).
    bool RayBox(const Vec3& origin, const Vec3& dir, const Vec3& lo, const Vec3& hi, float maxT, float& outT,
                Vec3& outNormal);

    // Pendulum period, wire length bound, release keeps the velocity, slack wire is ballistic, reel in
    // shortens and lifts, energy kept over a swing, ray / box hits. One line: "OK|ERR checks=N failed=M | ok
    // <check> <detail> | NG <check> ..." (the debug pipe reads one line per reply).
    std::string RunSwingSelfTest();
}
