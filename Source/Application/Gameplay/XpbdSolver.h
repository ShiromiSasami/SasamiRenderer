#pragma once
#include "Gameplay/TriangleBvh.h"

#include <cstdint>
#include <string>
#include <utility>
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
// Rigid bodies (Mueller et al. 2020, "Detailed Rigid Body Simulation with Extended Position Based
// Dynamics", Algorithm 2) share the sub-step loop: predict x and q (with the gyroscopic term), solve
// joints and collisions as positional / angular corrections with generalized inverse masses
// (eq. 2-9, 11-14), then v = dx / h and omega = 2 dq.xyz / h. Joints pin an attachment point of each
// side together and clamp the swing (cone around the twist axes) and the twist (angle of the
// reference axes about the mean twist axis), as the paper's 3.4.2. Bodies are capsules (local y axis) for
// collision against the ground and the BVH: the closest segment / triangle points (alternating
// projection, plus both end points) are pushed out by the radius. Body friction is velocity-level
// like the particles' (tangential v and omega scaled by 1 - friction on contact).
// Convex hull bodies (XpbdSolverConvex.cpp) collide with the ground and with each other: a sweep
// over x of bounding spheres finds the pairs once per sub-step, then every vertex of one hull inside
// the other is pushed out along the pair's least-overlap face normal (SAT over face axes; vertex-face
// contacts only; a vertex up to 0.1 mm outside counts, so equal boxes stacked edge on edge still touch). Their friction is the
// paper's dynamic friction at each contact point (settings.friction = Coulomb mu), not the
// velocity scaling of the capsules, so a box can tip over an edge.
// Not here yet: rigid sub-step tunnelling (no crossing test for bodies), capsule-capsule, capsule-hull,
// hull-BVH, hull edge-edge contacts, sleeping, particle-body and particle-particle collision, damping
// other than the implicit integrator's.
namespace SasamiEngine::Application::Gameplay
{
    using Renderer::Anim::Quat;

    constexpr uint32_t XPBD_WORLD = 0xFFFFFFFFu;   // joint side fixed to the world

    struct XpbdBody
    {
        Vec3 position{};
        Vec3 prevPosition{};
        Vec3 velocity{};
        Vec3 angularVelocity{};        // world space, rad/s
        Quat rotation{};
        Quat prevRotation{};
        float invMass = 1.0f;          // 0 = static
        Vec3 invInertia{};             // body-space principal axes, 0 = does not rotate about that axis
        float radius = 0.05f;          // capsule along the local y axis
        float halfHeight = 0.0f;       // half the segment length, 0 = sphere
        int32_t hull = -1;             // index into XpbdSolver::Hulls(), -1 = the capsule above
        bool contact = false;
        Vec3 contactNormal{};
    };

    struct XpbdJoint
    {
        uint32_t body0 = XPBD_WORLD;   // parent
        uint32_t body1 = XPBD_WORLD;   // child
        Vec3 anchor0{};                // body space (world space for XPBD_WORLD)
        Vec3 anchor1{};
        Vec3 axis0{ 1.0f, 0.0f, 0.0f };  // twist axis in body space (unit)
        Vec3 axis1{ 1.0f, 0.0f, 0.0f };
        Vec3 ref0{ 0.0f, 1.0f, 0.0f };   // twist reference in body space (unit, perpendicular to the axis)
        Vec3 ref1{ 0.0f, 1.0f, 0.0f };
        float compliance = 0.0f;       // of the point constraint, m/N
        float maxSwing = -1.0f;        // radians, < 0 = free
        float maxTwist = -1.0f;        // radians (+-), < 0 = free
        float lambdaPos = 0.0f;
        float lambdaSwing = 0.0f;
        float lambdaTwist = 0.0f;
    };

    struct XpbdPlane
    {
        Vec3 normal{};                 // outward, unit
        float offset = 0.0f;           // Dot(normal, p) = offset on the face
    };

    struct XpbdConvexHull
    {
        std::vector<Vec3> vertices;    // body space, about the center of mass
        std::vector<XpbdPlane> planes; // body space
        float boundRadius = 0.0f;      // max |vertex|, set by AddHull
    };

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
        float friction = 0.5f;         // tangential velocity removed on contact, [0, 1]; Coulomb mu for hull bodies
    };

    struct XpbdStepStats
    {
        uint32_t subSteps = 0;
        uint32_t contacts = 0;         // pushes applied
        uint32_t candidates = 0;       // triangles returned by the BVH queries
        uint32_t hullPairs = 0;        // hull body pairs whose bounding spheres overlapped, summed over sub-steps
        float maxStretch = 0.0f;       // max |C| / restLength after the last sub-step
        float maxJointError = 0.0f;    // max attachment point gap after the last sub-step, m
        float maxLimitExcess = 0.0f;   // max swing / twist beyond its limit after the last sub-step, rad
    };

    // Solid capsule (cylinder of half length halfHeight + two hemispheres) about its center, local y
    // = segment axis. halfHeight 0 gives the solid sphere 2/5 m r^2. Returns 1 / I per axis.
    Vec3 CapsuleInvInertia(float mass, float radius, float halfHeight);

    // Box about its center, axes = body axes.
    XpbdConvexHull MakeBoxHull(const Vec3& halfExtents);
    Vec3 BoxInvInertia(float mass, const Vec3& halfExtents);

    // Swing (angle between the twist axes) and twist (signed angle from the reference of body1 to that
    // of body0 about the mean twist axis) of a joint, in radians.
    void XpbdJointAngles(const XpbdJoint& joint, const std::vector<XpbdBody>& bodies, float& outSwing, float& outTwist);

    class XpbdSolver
    {
    public:
        void SetSettings(const XpbdSettings& settings) { m_settings = settings; }
        const XpbdSettings& Settings() const { return m_settings; }

        void Clear();
        uint32_t AddParticle(const Vec3& position, float invMass, float radius);
        // restLength < 0 takes the current distance.
        uint32_t AddDistance(uint32_t a, uint32_t b, float compliance, float restLength = -1.0f);
        // invMass 0 = static (invInertia is then ignored).
        uint32_t AddBody(const Vec3& position, const Quat& rotation, float invMass, const Vec3& invInertia,
                         float radius, float halfHeight);
        // Joint at the world point `at`, twist axis and reference given in world space; the body-space
        // anchors and axes are taken from the current poses (the reference is made perpendicular).
        uint32_t AddJoint(uint32_t body0, uint32_t body1, const Vec3& at, const Vec3& twistAxis, const Vec3& reference,
                          float maxSwing, float maxTwist, float compliance = 0.0f);
        uint32_t AddHull(XpbdConvexHull hull);
        // Body shaped by AddHull's hull (radius / halfHeight are unused).
        uint32_t AddHullBody(const Vec3& position, const Quat& rotation, float invMass, const Vec3& invInertia, uint32_t hull);

        // bvh may be null (ground only).
        XpbdStepStats Step(float dt, const TriangleBvh* bvh);

        std::vector<XpbdParticle>& Particles() { return m_particles; }
        const std::vector<XpbdParticle>& Particles() const { return m_particles; }
        const std::vector<XpbdDistanceConstraint>& Distances() const { return m_distances; }
        std::vector<XpbdBody>& Bodies() { return m_bodies; }
        const std::vector<XpbdBody>& Bodies() const { return m_bodies; }
        const std::vector<XpbdJoint>& Joints() const { return m_joints; }
        const std::vector<XpbdConvexHull>& Hulls() const { return m_hulls; }

    private:
        void SolveDistances(float alphaScale);
        void SolveJoints(float alphaScale);
        void SolveCollisions(const TriangleBvh* bvh, XpbdStepStats& stats);
        void SolveBodyCollisions(const TriangleBvh* bvh, XpbdStepStats& stats);
        void FindHullPairs(XpbdStepStats& stats);
        void SolveHullContacts(XpbdStepStats& stats);
        // Moves onA (on body a) to onB (on body b, XPBD_WORLD = fixed); normal points from b to a.
        void PushContact(uint32_t a, uint32_t b, const Vec3& onA, const Vec3& onB, const Vec3& normal, XpbdStepStats& stats);
        // Dynamic friction of the sub-step's hull contacts on the velocities (paper 3.6, eq. 30-33).
        void SolveHullFriction(float h);

        struct HullContact
        {
            uint32_t a = 0;
            uint32_t b = XPBD_WORLD;
            Vec3 localA{};             // contact point in body space of a / b (world space for XPBD_WORLD)
            Vec3 localB{};
            Vec3 normal{};             // from b to a
            float lambda = 0.0f;       // normal correction, f_n = lambda / h^2
        };

        XpbdSettings m_settings;
        std::vector<XpbdParticle> m_particles;
        std::vector<XpbdDistanceConstraint> m_distances;
        std::vector<XpbdBody> m_bodies;
        std::vector<XpbdJoint> m_joints;
        std::vector<uint32_t> m_query;
        // Per particle, then per body (size particles + bodies + 1), into m_candidates.
        std::vector<uint32_t> m_candidateOffsets;
        std::vector<uint32_t> m_candidates;
        std::vector<XpbdConvexHull> m_hulls;
        std::vector<uint32_t> m_sweep;
        std::vector<std::pair<uint32_t, uint32_t>> m_hullPairs;
        std::vector<HullContact> m_hullContacts;
    };

    // Pendulum period, rigid chain length, compliant stretch = m g compliance, ground and BVH plate /
    // slope (no tunnelling); rigid: physical pendulum period, cone and twist limits held, capsule on
    // the ground and on a BVH plate.
    std::string RunXpbdSelfTest();
}

namespace SasamiEngine { using namespace Application; }
