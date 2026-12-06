#pragma once
#include "SwingPhysics.h"
#include "Gameplay/CapsuleCharacterController.h"

#include <string>

namespace SasamiEngine::Sample::Swing
{
    class SwingStage;

    // What the app hands the player each fixed step.
    struct SwingInput
    {
        Vec3 stickWorld{};        // camera relative WASD turned into a horizontal world direction, length <= 1
        bool sprint = false;
        bool jumpPressed = false; // edge: jump on the ground
        bool reelIn = false;      // held: shorten the wire
        bool reelOut = false;     // held: lengthen the wire
    };

    struct GroundSettings
    {
        float runSpeed = 6.0f;
        float sprintSpeed = 10.0f;
        float jumpSpeed = 6.5f;
        float accelHalflife = 0.08f;    // s for the speed gap to halve while running
        float landingHalflife = 0.45f;  // same, while faster than run speed (landing from a swing keeps its momentum a while)
        float fireHopSpeed = 3.0f;      // upward speed given when the wire is shot from the ground
        float swingClearance = 1.0f;    // the wire reels itself in until the arc's bottom keeps the body this far off the ground
    };

    enum class SwingState { Ground, Air, Swing };

    // The body: a capsule (feet position) moved through the stage collision. On the ground it runs with a
    // spring on the horizontal velocity; in the air or on the wire the body centre is stepped by StepBody and
    // the capsule makes that move, and a contact (actual move differs from the asked one) takes the capsule's
    // velocity. The capsule's own gravity is 0; gravity comes from SwingSettings.
    class SwingPlayer
    {
    public:
        void Reset(const Vec3& feet, float yaw);
        void Step(const SwingStage& stage, const SwingInput& input, float dt);

        // Ray from the camera; the anchor must be within maxWireLength of the body centre.
        bool Aim(const SwingStage& stage, const Vec3& origin, const Vec3& dir, Vec3& outAnchor) const;
        bool FireWire(const SwingStage& stage, const Vec3& origin, const Vec3& dir);
        // Hangs the wire on a given point (debug command); false when too far. When the arc's bottom would
        // scrape the ground below the anchor, the wire then reels in at reelSpeed until it clears it.
        bool AttachAt(const SwingStage& stage, const Vec3& anchor);
        void ReleaseWire();

        SwingState State() const;
        const char* StateName() const;
        Vec3 Feet() const { return m_capsule.Position(); }
        Vec3 Center() const;
        const Vec3& Velocity() const { return m_velocity; }
        float Yaw() const { return m_yaw; }
        const WireState& Wire() const { return m_wire; }
        bool WireTaut() const { return m_taut; }
        bool Grounded() const { return m_capsule.IsGrounded(); }

        SwingSettings& Settings() { return m_settings; }
        GroundSettings& Ground() { return m_ground; }

        // "state=... pos=x,y,z vel=x,y,z speed=... grounded=0|1 wire=0|1 anchor=x,y,z len=... dist=... taut=0|1".
        std::string Status() const;

    private:
        void StepGround(const SwingStage& stage, const SwingInput& input, float dt);
        void StepAir(const SwingStage& stage, const SwingInput& input, float dt);

        Application::Gameplay::CapsuleCharacterController m_capsule;
        SwingSettings m_settings;
        GroundSettings m_ground;
        WireState m_wire;
        Vec3 m_velocity{};
        float m_yaw = 0.0f;
        float m_autoReelLength = 0.0f;   // the wire reels in by itself down to this length
        bool m_taut = false;
    };
}
