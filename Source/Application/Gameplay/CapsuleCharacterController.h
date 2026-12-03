#pragma once
#include "Gameplay/TriangleBvh.h"

#include <cstdint>
#include <string>
#include <vector>

// Kinematic capsule character controller against a static triangle soup (collide and slide).
// Design reference only: Jolt Physics CharacterVirtual (MIT) and the PhysX character controller
// (BSD-3); no code taken. The capsule stays upright; Position() is the bottom of the capsule.
//  - the move is split into sub-steps of at most radius/2, and after each one the capsule is pushed
//    out of every triangle closer than radius (closest points of segment and triangle, Ericson 2005
//    ch. 5), a few iterations; the remaining displacement loses its component into the contact.
//  - walkable contacts (normal.y >= cos(maxSlope)) push straight up and ground the capsule, steeper
//    ones push horizontally (so a steep slope is not climbed), ceilings along their normal.
//  - step up: when a grounded horizontal move is blocked, retry it as up stepHeight / across /
//    down stepHeight + snap, kept only if it lands on walkable ground further along. The "across"
//    part moves at least one radius (not just this frame's travel), so the capsule can get past
//    the step's edge; a climb therefore advances up to one radius more than requested that frame.
//  - snap: a capsule that was grounded and is not moving up is pulled down by up to snapDistance.
// Not handled: moving platforms, other characters, rotation of the capsule, continuous collision of
// sub-steps against triangles thinner than radius/2 (tunnelling through thin walls is possible at
// very high speed only, because sub-steps are radius/2 long).
// Independent of CharacterMovement (which only asks a GroundQuery for the ground height); hooking the
// two together is not done yet.
namespace SasamiEngine::Application::Gameplay
{
    struct CapsuleControllerSettings
    {
        float radius = 0.3f;
        float height = 1.8f;          // total, both caps included (>= 2 * radius)
        float maxSlopeDeg = 45.0f;
        float stepHeight = 0.3f;
        float snapDistance = 0.2f;
        float gravity = -9.81f;
        int iterations = 4;           // push-out passes per sub-step
    };

    struct CapsuleMoveStats
    {
        uint32_t subSteps = 0;
        uint32_t contacts = 0;        // pushes applied
        uint32_t candidates = 0;      // triangles returned by the BVH queries
        bool stepped = false;         // a step-up was taken
        bool snapped = false;         // snapped down to the ground
    };

    class CapsuleCharacterController
    {
    public:
        void SetSettings(const CapsuleControllerSettings& settings) { m_settings = settings; }
        const CapsuleControllerSettings& Settings() const { return m_settings; }

        // Teleport (no collision); clears the vertical speed and the ground state.
        void SetPosition(const Vec3& feet);
        const Vec3& Position() const { return m_position; }
        // Velocity actually achieved by the last Move (displacement / dt).
        const Vec3& Velocity() const { return m_velocity; }
        float VerticalSpeed() const { return m_verticalSpeed; }
        bool IsGrounded() const { return m_grounded; }
        const Vec3& GroundNormal() const { return m_groundNormal; }

        // Sets an upward speed and leaves the ground.
        void Jump(float speed);

        // Moves with the horizontal velocity (y ignored) plus the controller's own vertical speed
        // (gravity while airborne), resolving collisions against bvh.
        CapsuleMoveStats Move(const TriangleBvh& bvh, const Vec3& horizontalVelocity, float dt);

    private:
        // Moves by disp in sub-steps, resolving contacts; updates m_position / grounded state.
        void SlideMove(const TriangleBvh& bvh, Vec3 disp, CapsuleMoveStats& stats);
        // Pushes the capsule out of nearby triangles; rem (may be null) loses its component into contacts.
        void Resolve(const TriangleBvh& bvh, Vec3* rem, CapsuleMoveStats& stats);

        CapsuleControllerSettings m_settings;
        Vec3 m_position{};
        Vec3 m_velocity{};
        float m_verticalSpeed = 0.0f;
        bool m_grounded = false;
        Vec3 m_groundNormal{ 0.0f, 1.0f, 0.0f };
        std::vector<uint32_t> m_query;
    };

    // Closest points between segment [a, b] and a triangle; returns the distance (0 when the segment
    // pierces the triangle). Exposed for the selftest.
    float ClosestSegmentTriangle(const Vec3& a, const Vec3& b, const CollisionTriangle& tri,
                                 Vec3& outOnSegment, Vec3& outOnTriangle);

    // Capsule + TriangleBvh self-test (flat ground, wall slide, step, steep slope, snap, BVH queries).
    std::string RunCapsuleSelfTest();
}

namespace SasamiEngine { using namespace Application; }
