#include "SwingPlayer.h"
#include "SwingStage.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace SasamiEngine::Sample::Swing
{

    namespace
    {
        constexpr float BODY_HEIGHT = 1.6f;
        constexpr float BODY_RADIUS = 0.3f;
        constexpr float AIM_RANGE = 120.0f;   // ray length from the camera, before the body distance check

        Vec3 Horizontal(const Vec3& v) { return { v.x, 0.0f, v.z }; }
    }

    void SwingPlayer::Reset(const Vec3& feet, float yaw)
    {
        Application::Gameplay::CapsuleControllerSettings capsule;
        capsule.radius = BODY_RADIUS;
        capsule.height = BODY_HEIGHT;
        capsule.gravity = 0.0f;   // gravity is applied here (StepBody), not by the capsule
        m_capsule.SetSettings(capsule);
        m_capsule.SetPosition(feet);
        m_velocity = {};
        m_wire = {};
        m_taut = false;
        m_yaw = yaw;
    }

    Vec3 SwingPlayer::Center() const
    {
        return m_capsule.Position() + Vec3{ 0.0f, BODY_HEIGHT * 0.5f, 0.0f };
    }

    SwingState SwingPlayer::State() const
    {
        if (m_wire.attached) {
            return SwingState::Swing;
        }
        return m_capsule.IsGrounded() ? SwingState::Ground : SwingState::Air;
    }

    const char* SwingPlayer::StateName() const
    {
        switch (State()) {
        case SwingState::Ground: return "ground";
        case SwingState::Air: return "air";
        case SwingState::Swing: return "swing";
        }
        return "?";
    }

    bool SwingPlayer::Aim(const SwingStage& stage, const Vec3& origin, const Vec3& dir, Vec3& outAnchor) const
    {
        const Vec3 unit = Normalize(dir);
        float t = 0.0f;
        Vec3 normal{};
        if (!stage.Raycast(origin, unit, AIM_RANGE, t, normal)) {
            return false;
        }
        const Vec3 hit = origin + unit * t;
        if (Length(hit - Center()) > m_settings.maxWireLength) {
            return false;
        }
        outAnchor = hit;
        return true;
    }

    bool SwingPlayer::FireWire(const SwingStage& stage, const Vec3& origin, const Vec3& dir)
    {
        Vec3 anchor{};
        return Aim(stage, origin, dir, anchor) && AttachAt(stage, anchor);
    }

    bool SwingPlayer::AttachAt(const SwingStage& stage, const Vec3& anchor)
    {
        const float distance = Length(anchor - Center());
        if (distance > m_settings.maxWireLength || distance < 1e-3f) {
            return false;
        }
        m_wire.attached = true;
        m_wire.anchor = anchor;
        m_wire.length = std::max(distance, m_settings.minWireLength);
        // Ground under the anchor (started just below it so the beam the wire hangs on is not hit).
        m_autoReelLength = m_wire.length;
        float groundT = 0.0f;
        Vec3 normal{};
        if (stage.Raycast(anchor - Vec3{ 0.0f, 0.05f, 0.0f }, Vec3{ 0.0f, -1.0f, 0.0f }, AIM_RANGE, groundT, normal)) {
            const float clear = groundT + 0.05f - BODY_HEIGHT * 0.5f - m_ground.swingClearance;
            m_autoReelLength = std::max(std::min(m_wire.length, clear), m_settings.minWireLength);
        }
        if (m_capsule.IsGrounded()) {
            // Off the ground so the swing starts; on the ground the wire would only drag the capsule along.
            m_velocity.y = std::max(m_velocity.y, m_ground.fireHopSpeed);
            m_capsule.Jump(m_velocity.y);
        }
        return true;
    }

    void SwingPlayer::ReleaseWire()
    {
        m_wire.attached = false;
        m_taut = false;
    }

    void SwingPlayer::Step(const SwingStage& stage, const SwingInput& input, float dt)
    {
        if (dt <= 0.0f) {
            return;
        }
        if (m_wire.attached) {
            const float reel = (input.reelOut ? 1.0f : 0.0f) - (input.reelIn ? 1.0f : 0.0f);
            m_wire.length = std::clamp(m_wire.length + reel * m_settings.reelSpeed * dt,
                                       m_settings.minWireLength, m_settings.maxWireLength);
            if (input.reelOut) {
                m_autoReelLength = std::max(m_autoReelLength, m_wire.length);   // the player asked for a longer wire
            }
            else if (m_wire.length > m_autoReelLength) {
                m_wire.length = std::max(m_autoReelLength, m_wire.length - m_settings.reelSpeed * dt);
            }
        }
        if (m_capsule.IsGrounded() && !m_wire.attached) {
            StepGround(stage, input, dt);
        } else {
            StepAir(stage, input, dt);
        }

        const Vec3 flat = Horizontal(m_velocity);
        if (Length(flat) > 0.5f) {
            m_yaw = std::atan2(flat.x, flat.z);
        }
    }

    void SwingPlayer::StepGround(const SwingStage& stage, const SwingInput& input, float dt)
    {
        const float maxSpeed = input.sprint ? m_ground.sprintSpeed : m_ground.runSpeed;
        const Vec3 goal = Horizontal(input.stickWorld) * maxSpeed;
        Vec3 flat = Horizontal(m_velocity);
        // Faster than running (just landed from a swing): ease off slowly so the momentum carries on.
        const float halflife = Length(flat) > m_ground.sprintSpeed + 0.5f ? m_ground.landingHalflife : m_ground.accelHalflife;
        flat = goal + (flat - goal) * std::exp2(-dt / std::max(halflife, 1e-4f));

        if (input.jumpPressed) {
            m_velocity = Vec3{ flat.x, m_ground.jumpSpeed, flat.z };
            m_capsule.Jump(m_ground.jumpSpeed);
            StepAir(stage, SwingInput{ input.stickWorld }, dt);
            return;
        }
        m_capsule.Move(stage.Collision(), flat, dt);
        // Blocked by a wall: the velocity follows what the capsule could do.
        const Vec3 actual = Horizontal(m_capsule.Velocity());
        m_velocity = Length(actual - flat) * dt > 1e-4f ? actual : flat;
        m_velocity.y = 0.0f;
    }

    void SwingPlayer::StepAir(const SwingStage& stage, const SwingInput& input, float dt)
    {
        Vec3 accel = SteeringAccel(Center(), input.stickWorld, m_wire, m_settings);
        const Vec3 flat = Horizontal(m_velocity);
        if (!m_wire.attached && Length(flat) >= m_ground.runSpeed) {
            // Free in the air the stick turns and brakes but does not speed up past the run speed
            // (otherwise holding forward after a jump accelerated up to airAccel / airDrag = 80 m/s).
            const Vec3 heading = Normalize(flat);
            accel = accel - heading * std::max(Dot(accel, heading), 0.0f);
        }
        Vec3 displacement{};
        m_taut = StepBody(Center(), m_velocity, accel, m_wire, m_settings, dt, displacement);

        const Vec3 before = m_capsule.Position();
        m_capsule.Jump(displacement.y / dt);
        m_capsule.Move(stage.Collision(), Vec3{ displacement.x / dt, 0.0f, displacement.z / dt }, dt);
        const Vec3 moved = m_capsule.Position() - before;
        if (Length(moved - displacement) > 1e-4f) {
            // A contact: what the capsule could do, but never faster than asked (the projection
            // onto the wire sphere is in the displacement, not in the velocity).
            const Vec3 contactVelocity = moved * (1.0f / dt);
            m_velocity = Length(contactVelocity) > Length(m_velocity) ? Normalize(contactVelocity) * Length(m_velocity)
                                                                      : contactVelocity;
        }
        if (m_capsule.IsGrounded() && m_velocity.y < 0.0f) {
            m_velocity.y = 0.0f;
        }
    }

    std::string SwingPlayer::Status() const
    {
        const Vec3 p = Feet();
        const Vec3& v = m_velocity;
        const float distance = m_wire.attached ? Length(Center() - m_wire.anchor) : 0.0f;
        char line[512];
        std::snprintf(line, sizeof(line),
                      "state=%s pos=%.3f,%.3f,%.3f vel=%.3f,%.3f,%.3f speed=%.3f grounded=%d wire=%d anchor=%.3f,%.3f,%.3f "
                      "len=%.3f dist=%.3f taut=%d yaw=%.3f",
                      StateName(), p.x, p.y, p.z, v.x, v.y, v.z, Length(v), m_capsule.IsGrounded() ? 1 : 0,
                      m_wire.attached ? 1 : 0, m_wire.anchor.x, m_wire.anchor.y, m_wire.anchor.z, m_wire.length,
                      distance, m_taut ? 1 : 0, m_yaw);
        return line;
    }
}
