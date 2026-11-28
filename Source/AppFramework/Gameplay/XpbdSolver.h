#pragma once
#include "Gameplay/TriangleBvh.h"

#include <cstdint>
#include <string>
#include <vector>

// XPBD particle solver (Macklin, Mueller & Chentanez 2016, "XPBD: Position-Based Simulation of
// Compliant Constrained Dynamics"; PBD of Mueller et al. 2007). Per sub-step h = dt / substeps:
//  - predict: v += g h, prev = x, x += v h (particles with invMass 0 stay pinned)
//  - iterations x (distance constraints, then collisions): lambda starts at 0 each sub-step,
//    dl = (-C - a~ lambda) / (sum w |grad C|^2 + a~), a~ = compliance / h^2 (eq. 18)
//  - v = (x - prev) / h, then the tangential velocity of a particle that touched something is
//    scaled by (1 - friction) (a velocity-level stand-in, not the paper's positional friction).
// Collisions: the plane y = groundY and the triangles of a TriangleBvh, as unilateral pushes of
// the particle radius out of the closest point (Ericson 2005 5.1.5). A particle whose closest
// path from its sub-step start crosses the triangle is put back on the start side, at the
// crossing point + radius. Triangles are queried once per sub-step with the box of prev / x + radius.
// Not here yet: joint cone / twist limits on rigid bodies (Mueller et al. 2020, separate task),
// particle-particle collision, damping other than the implicit integrator's.
namespace SasamiEngine::App::Gameplay
{
    struct XpbdParticle
    {
        Vec3 position{};
        Vec3 prev{};
        Vec3 velocity{};
        float invMass = 1.0f;          // 0 = pinned
        float radius = 0.05f;
        bool contact = false;          // touched ground / a triangle in the last sub-step
        Vec3 contactNormal{};          // normal of the last push (friction direction)
    };

    struct XpbdDistanceConstraint
    {
        uint32_t a = 0;
        uint32_t b = 0;
        float restLength = 1.0f;
        float compliance = 0.0f;       // m/N (inverse stiffness), 0 = rigid
        float lambda = 0.0f;
    };

    struct XpbdSettings
    {
        int substeps = 10;
        int iterations = 1;
        Vec3 gravity{ 0.0f, -9.81f, 0.0f };
        bool useGround = true;
        float groundY = 0.0f;
        float friction = 0.5f;         // tangential velocity removed on contact, [0, 1]
    };

    struct XpbdStepStats
    {
        uint32_t subSteps = 0;
        uint32_t contacts = 0;         // pushes applied
        uint32_t candidates = 0;       // triangles returned by the BVH queries
        float maxStretch = 0.0f;       // max |C| / restLength after the last sub-step
    };

    class XpbdSolver
    {
    public:
        void SetSettings(const XpbdSettings& settings) { m_settings = settings; }
        const XpbdSettings& Settings() const { return m_settings; }

        void Clear();
        uint32_t AddParticle(const Vec3& position, float invMass, float radius);
        // restLength < 0 takes the current distance.
        uint32_t AddDistance(uint32_t a, uint32_t b, float compliance, float restLength = -1.0f);

        // bvh may be null (ground only).
        XpbdStepStats Step(float dt, const TriangleBvh* bvh);

        std::vector<XpbdParticle>& Particles() { return m_particles; }
        const std::vector<XpbdParticle>& Particles() const { return m_particles; }
        const std::vector<XpbdDistanceConstraint>& Distances() const { return m_distances; }

    private:
        void SolveDistances(float alphaScale);
        void SolveCollisions(const TriangleBvh* bvh, XpbdStepStats& stats);

        XpbdSettings m_settings;
        std::vector<XpbdParticle> m_particles;
        std::vector<XpbdDistanceConstraint> m_distances;
        std::vector<uint32_t> m_query;
        std::vector<uint32_t> m_candidateOffsets;  // per particle, into m_candidates (size n + 1)
        std::vector<uint32_t> m_candidates;
    };

    // Pendulum period, rigid chain length, compliant stretch = m g compliance, ground and BVH plate /
    // slope (no tunnelling).
    std::string RunXpbdSelfTest();
}

namespace SasamiEngine { using namespace App; }
