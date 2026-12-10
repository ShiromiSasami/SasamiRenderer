#pragma once
#include "Renderer/Animation/AnimMath.h"

#include <functional>
#include <string>
#include <vector>

// Secondary motion for hair, skirts and accessories: VRM SpringBone compatible Verlet (task 20261102-todo229).
// Algorithm after the VRM spec (VRMC_springBone-1.0 README, non-normative section) and UniVRM 0.x
// VRMSpringBoneLogic: per joint, tail = tail + (tail - prevTail) * (1 - drag) + restDir * stiffness * dt
// + gravity * dt, then the tail is put back at bone length, pushed out of collider spheres, and the joint is
// turned so that its bone points at the tail. Inertia comes only from how the animated parents move.
// Differences from VRM: fixed 1/60 s substeps (VRM's inertia term has no dt, so it depends on the frame rate),
// and the rest direction uses the animated local rotation (equal to VRM's initial local rotation when the clip
// does not drive the joint). No center space, no capsules (VRM 0.x has spheres only), no angle limits.
// Lives in Gameplay (not Renderer/Animation) so that samples can use it; it only needs the Anim math kit.
namespace SasamiEngine::inline Application::Gameplay
{
    using Renderer::Anim::Mat4;
    using Renderer::Anim::Vec3;

    struct SpringBoneGroup
    {
        std::vector<int> roots;          // node indices; every descendant of a root is a joint too (VRM 0.x)
        float stiffness = 1.0f;
        float drag = 0.4f;
        float gravityPower = 0.0f;
        Vec3 gravityDir{ 0.0f, -1.0f, 0.0f };   // world space
        float hitRadius = 0.02f;
        std::vector<int> colliderGroups; // indices into SpringBoneSetup::colliderGroups
    };

    struct SpringBoneSphere
    {
        Vec3 offset{};                   // in the collider node's space
        float radius = 0.0f;
    };

    struct SpringBoneColliderGroup
    {
        int node = -1;
        std::vector<SpringBoneSphere> spheres;
    };

    struct SpringBoneSetup
    {
        std::vector<SpringBoneGroup> groups;
        std::vector<SpringBoneColliderGroup> colliderGroups;
    };

    // Fallback for models without VRM data: one group whose roots are the nodes named "HairJoint*" or "J_Sec_*"
    // whose parent is not, with fixed parameters and no colliders.
    SpringBoneSetup BuildSpringBoneSetupFromNames(const std::vector<std::string>& names, const std::vector<int>& parents);

    // Works on one world matrix per node (column-major Mat4, which has the same bytes as the engine's row-vector
    // row-major matrices), so it serves both a Skeleton's ModelPose and a raw glTF node hierarchy.
    class SpringBoneSolver
    {
    public:
        static constexpr float STEP = 1.0f / 60.0f;
        static constexpr int MAX_STEPS = 4;      // per Update; time beyond that is dropped
        // A tail farther than this from where the pose puts it (world units) means the body jumped
        // (loop of a root-motion clip, scrub, placement change): every tail is put back on the pose.
        static constexpr float TELEPORT_DISTANCE = 0.5f;

        // `parents` has one entry per node (-1 = root); `restWorld` is the rest pose and fixes each joint's
        // tail offset and length. Invalid node indices in `setup` are skipped. Resets the tails to `restWorld`.
        void Init(const SpringBoneSetup& setup, const std::vector<int>& parents, const std::vector<Mat4>& restWorld);
        // Puts every tail on the given (animated) pose with zero velocity.
        void Reset(const std::vector<Mat4>& world);
        // In: animated world matrices. Out: spring joints turned and their descendants moved along.
        // dt <= 0 re-applies the current tails without simulating.
        void Update(std::vector<Mat4>& world, float dt);

        // External velocity (world units/s) at a tail position, added as velocity * step like gravity.
        // Empty = none. Meant for the fluid wind field (IWindVelocityField) later.
        std::function<Vec3(const Vec3&)> externalVelocity;

        size_t JointCount() const { return m_joints.size(); }
        size_t SphereCount() const;
        int ResetCount() const { return m_resetCount; }

    private:
        struct Joint
        {
            int node = -1;
            int group = -1;
            Vec3 localTail{};    // tail in the node's space
            Vec3 prevTail{};     // world
            Vec3 curTail{};      // world
        };

        void Pass(std::vector<Mat4>& world, const std::vector<Mat4>& animWorld, bool simulate);

        SpringBoneSetup m_setup;
        std::vector<int> m_parents;
        std::vector<int> m_order;          // parent-first
        std::vector<int> m_jointOfNode;    // joint index per node, -1 if none
        std::vector<Joint> m_joints;
        std::vector<char> m_moved;         // per node, scratch for Pass
        std::vector<Mat4> m_anim;          // scratch copy of the animated pose
        float m_accumulator = 0.0f;
        int m_resetCount = 0;
    };

    // CPU checks of the solver (chain length, lag, return to rest, substep split, sphere, teleport, name roots).
    // Same output format as RunAnimSelfTest.
    std::string RunSpringBoneSelfTest();
}
