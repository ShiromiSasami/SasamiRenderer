#pragma once

#include "Renderer/Simulation/MolecularForce.h"

#include <cstdint>
#include <vector>

namespace SasamiEngine::Renderer::ParticleCharacter
{
    using Renderer::Simulation::MolecularForce;

    struct MolecularBodySettings
    {
        float halflife = 0.06f;          // spring halflife (s) of a fully bonded particle toward its target
        float bondRate = 2.0f;           // bond change per second once a particle's delay has passed
        float bondDelaySpread = 0.6f;    // per-particle delay before its bond starts changing: hash * spread
        float bondDelayPerHeight = 0.0f; // extra delay per model unit above `centre[1]` (a wave up or down)
        MolecularForce force = MolecularForce::Scatter;
        float scatterSpeed = 2.5f;       // Scatter: initial speed along the normal when a particle releases
        float swirlRate = 3.0f;          // Swirl: tangential speed (units/s) per unit radius, capped below
        float swirlRise = 0.8f;          // Swirl: upward speed (units/s)
        float gravity = 9.8f;            // Scatter / Melt: downward acceleration
        float drag = 0.6f;               // free-motion velocity decay rate (1/s): v *= exp(-drag dt)
        float floorY = 0.0f;             // particles never go below it (Melt pools here)
        float restitution = 0.2f;        // normal velocity kept on a floor hit
        float windResponse = 2.5f;       // Wind: 1 / drag time (1/s) of the relaxation toward the air velocity
        float windGravityScale = 0.15f;  // Wind: share of `gravity` that still pulls (light flakes)
        float centre[3] = { 0.0f, 0.0f, 0.0f };
    };

    // Stage 5c: what a collider looks like from one point.
    struct ParticleColliderSample
    {
        float distance = 0.0f;                     // signed, world units, < 0 inside
        float normal[3] = { 0.0f, 1.0f, 0.0f };    // unit, pointing out of the collider
        float velocity[3] = { 0.0f, 0.0f, 0.0f };  // velocity of the collider surface there
    };

    class IParticleCollider
    {
    public:
        virtual ~IParticleCollider() = default;
        // false = p lies outside the collider's domain (nothing to touch). When the distance exceeds
        // maxDistance, normal and velocity may be left unset.
        virtual bool Sample(const float p[3], float maxDistance, ParticleColliderSample& out) const = 0;
    };

    struct ParticleCollisionSettings
    {
        float contact = 0.0f;      // a particle within this distance of the surface touches it (world units)
        bool release = true;       // a touching particle with bond >= minBond lets go (a local hit, no delay)
        float minBond = 0.5f;
        float impulse = 1.0f;      // release kick along the normal, on top of the collider velocity
        float regrow = 2.0f;       // seconds after letting go before it re-forms, 0 = never
        float restitution = 0.2f;  // normal velocity (relative to the collider) kept when a particle is pushed out
    };

    struct ParticleCollisionStats
    {
        uint32_t touched = 0;   // particles within contact
        uint32_t released = 0;  // ... that this call made let go
        uint32_t pushed = 0;    // ... that were moved out to the contact distance
    };

    // Particle body of a "molecular" character: every particle has a target on the animated surface
    // (SurfaceSampleSet interpolated over the current pose) and a bond in [0, 1]. A fully bonded
    // particle follows its target with Holden's exact critically damped spring; with bond b the
    // halflife is halflife / b, so b -> 0 lets go. The free part ((1 - b) of the force) is the chosen
    // MolecularForce plus drag. SetBondGoal(0) releases the body, SetBondGoal(1) re-forms it; each
    // particle starts moving its bond after its own delay, so the change ripples through the body.
    // The step is a per-particle function, so the serial and parallel steps are bit-identical (the GPU
    // twin, stage 2, has to match it the same way).
    class MolecularBody
    {
    public:
        // Places every particle on its target, at rest, with bond 1 and goal 1.
        void Reset(const float* targets, uint32_t count, uint32_t seed);
        uint32_t Count() const { return m_count; }

        // Starts moving every bond toward `goal` (0 or 1); per-particle delays restart now. Also drops
        // every pending local hit (Hit), so the whole body follows the new goal.
        void SetBondGoal(float goal);
        float BondGoal() const { return m_bondGoal; }

        // Local release (stage 5a): every particle within `radius` of `at` (current positions) lets go
        // after delay = spread * d / radius (its bond drops to 0 at once), gets a kick of impulse * (1 - 0.5 d / radius) away from `at`
        // (along its normal when it sits on `at`), and `regrow` seconds after its release goes back to the
        // body's goal (0 = never). A hit particle has goal 0 and ignores the body's release kick. Hitting
        // a particle again restarts its clock and kicks it again. Returns the number of particles hit.
        uint32_t Hit(const float at[3], float radius, float impulse, float regrow, float spread,
                     const float* normals);
        uint32_t HitParticles() const;   // particles with a pending local hit (released or waiting)
        // Count() entries once anything was hit (else empty): seconds since the hit, < 0 = no pending hit.
        const std::vector<float>& HitClocks() const { return m_hitClock; }
        uint32_t HitSerial() const { return m_hitSerial; }   // bumped by every Hit that hit a particle

        // targets / normals: Count() * 3 floats of the current pose. parallel = ParallelFor over chunks.
        // wind: Count() * 3 air velocities at the particles, read only in Wind mode (null = still air).
        void Step(const float* targets, const float* normals, float dt, const MolecularBodySettings& settings,
                  bool parallel, const float* wind = nullptr);

        const std::vector<float>& Positions() const { return m_position; }   // Count() * 3
        const std::vector<float>& Velocities() const { return m_velocity; }  // Count() * 3
        const std::vector<float>& Bonds() const { return m_bond; }           // Count()
        uint64_t FloorHits() const { return m_floorHits; }                   // cumulative over every Step
        const std::vector<float>& DelayHashes() const { return m_delayHash; } // Count(), fixed at Reset
        const std::vector<uint8_t>& Released() const { return m_released; }  // Count()
        float SinceGoalChange() const { return m_sinceGoalChange; }
        // What Step does to the goal clock, for a body whose particles are stepped elsewhere (GPU, stage 2b-2).
        void AdvanceGoalClock(float dt) { m_sinceGoalChange += dt; }

        // Distance of the farthest particle from its target.
        float MaxTargetDistance(const float* targets) const;

        // Position-based pull toward `goals` (Count() * 3, e.g. ShapeMatchingClusters goals), scaled by
        // each particle's free share (1 - bond): d = (g - x) * stiffness * (1 - b); x += d; v += d / dt
        // (Mueller et al. 2005 eq. 3, as a velocity change). Bonded particles stay with their spring.
        void PullTowardGoals(const float* goals, float stiffness, float dt);

        // Stage 5c: call after Step. While the body's goal is 1, a touching particle with bond >= minBond
        // and no pending hit becomes a local hit (as Hit with delay 0): its bond breaks on the next Step,
        // with a kick of normal * impulse + collider velocity, and it re-forms `regrow` s later. Every
        // touching particle that is not fully bonded (bond < 1) is moved out to the contact distance along
        // the normal and loses its inward velocity relative to the collider (restitution kept). Fully
        // bonded particles stay with their spring, so release=false leaves a formed body untouched.
        // Serial over the particles.
        ParticleCollisionStats Collide(const IParticleCollider& collider, const ParticleCollisionSettings& settings);

    private:
        void EnsureHitState();
        void StepRange(uint32_t begin, uint32_t end, const float* targets, const float* normals, const float* wind,
                       float dt, const MolecularBodySettings& settings, uint32_t* floorHits);

        uint32_t m_count = 0;
        std::vector<float> m_position;
        std::vector<float> m_velocity;
        std::vector<float> m_bond;
        std::vector<float> m_delayHash;   // per-particle hash in [0, 1), fixed at Reset
        std::vector<uint8_t> m_released;  // 1 once the particle got its release kick in this release
        float m_bondGoal = 1.0f;
        float m_sinceGoalChange = 0.0f;   // seconds since the last SetBondGoal
        // Local hits (stage 5a); empty until the first Hit, so Step skips them otherwise.
        std::vector<float> m_hitClock;    // seconds since the particle was hit, < 0 = not hit
        std::vector<float> m_hitDelay;    // seconds after the hit before it lets go
        std::vector<float> m_hitRegrow;   // seconds after letting go before it re-forms, 0 = never
        std::vector<float> m_hitKick;     // Count() * 3, velocity added when it lets go
        std::vector<uint8_t> m_hitKicked; // 1 once the kick was applied for the current hit
        uint32_t m_hitSerial = 0;
        uint64_t m_floorHits = 0;
    };

    struct ParticleRayHit
    {
        bool hit = false;
        uint32_t index = 0;   // particle index
        float t = 0.0f;       // ray distance to the front of the particle's pick sphere
    };

    // Stage 5b: the first particle a ray meets. Each particle is a sphere of radius
    // radius + radiusPerDistance * s (s = distance along the ray to the particle's closest point, so a
    // pixel-sized tolerance stays the same on screen); the hit with the smallest entry t wins, ties go
    // to the lower index. Spheres behind the origin (s <= 0) are skipped. bonds (Count(), may be null)
    // with minBond skips loose particles, so a click goes through flying debris to the body.
    // dir must be unit length.
    ParticleRayHit PickParticleOnRay(const float* positions, uint32_t count, const float origin[3], const float dir[3],
                                     float radius, float radiusPerDistance, const float* bonds = nullptr,
                                     float minBond = 0.0f);
}

namespace SasamiEngine { using namespace Renderer; }
