#pragma once
#include "Gameplay/XpbdSolver.h"
#include "Renderer/Animation/AnimPose.h"
#include "Renderer/Structures/Skeleton.h"

#include <string>
#include <vector>

// Ragdoll on the XPBD rigid bodies (task 20261125-ragdoll): one capsule per main humanoid bone, joints
// with cone / twist limits, and the hand-over between an animated pose and the simulation.
//  - Bones: CharacterAnimator::AutoConfigureHumanoid's guesses (head, spine of the look-at chain, legs
//    and pelvis of the foot IK) plus arms found the same way (name fragments "upperarm" / "arm",
//    "forearm" / "lowerarm" / "elbow", "hand" / "wrist"). Pelvis, spine, head, thigh, shin, foot,
//    upper arm, forearm, hand: up to 15 bodies.
//  - Capsules run from the bone to the next ragdoll bone (spine -> neck, foot -> toe, ...); head, hand
//    and a foot without a toe bone are extended along their parent capsule. The pelvis runs across the
//    hip joints (pelvis -> spine can be a few cm, too light for the legs and chest). Radii scale with the hip
//    width (distance between the thighs); masses are capsule volume x density.
//  - Joints sit at the child bone and limit swing / twist around the bind pose (UE's physics asset
//    constraints are also authored around the reference pose). There is no hinge: knees and elbows
//    bend both ways within their cone.
//  - Pose -> physics: every body is put where the animated bone is, with the velocity of the two
//    given poses (UE "SetAllBodiesBelowSimulatePhysics" + initial velocities from the animation).
//  - Physics -> pose: the bone rotations come from the bodies, the pelvis position too; every other
//    position follows the parent (bone lengths stay), bones without a body keep their animated local.
//  - Get-up: GetUpFrame says where to stand the character and whether it lies face up, and
//    RagdollBlendOut crossfades from the last ragdoll pose to the get-up animation.
// Not here: collisions between the capsules (XpbdSolver has no capsule-capsule contacts), powered
// (motor) joints that follow the animation, partial ragdolls, drawing the capsules.
namespace SasamiEngine::inline Application::Gameplay
{
    using Renderer::Anim::LocalPose;
    using Renderer::Anim::Mat4;
    using Renderer::Anim::ModelPose;

    enum class RagdollPart : uint8_t
    {
        Pelvis, Spine, Head, UpperLeg, LowerLeg, Foot, UpperArm, LowerArm, Hand,
    };

    const char* RagdollPartName(RagdollPart part);

    struct RagdollBody
    {
        RagdollPart part = RagdollPart::Pelvis;
        int bone = -1;                 // skeleton index
        int parentBody = -1;           // nearest ancestor with a body, -1 = the pelvis
        Quat boneInBody{};             // bone world rotation = body rotation * boneInBody
        Vec3 boneOffset{};             // bone position in body space (world units)
    };

    struct RagdollSettings
    {
        float density = 1000.0f;       // kg/m^3
        XpbdSettings solver;
    };

    struct RagdollGetUpFrame
    {
        Vec3 position{};               // under the pelvis, at the lowest capsule bottom
        float yaw = 0.0f;              // the way the character faces once up: toward the head when it
                                       // lies face down, toward the feet when face up (clip dependent)
        float rootYaw = 0.0f;          // yaw of the model root that makes it face `yaw` (VRoid faces
                                       // model -Z, so rootYaw = yaw - pi there; = yaw for a +Z model)
        bool faceUp = false;           // the belly (the way the toes point in the bind pose) points up
    };

    class Ragdoll
    {
    public:
        // Lays the bodies on the bind pose placed by modelToWorld (rotation, translation, uniform scale)
        // and joins them. False, and empty, without pelvis, spine, head and two legs. `skeleton` must
        // outlive the ragdoll.
        bool Build(const Skeleton& skeleton, const Mat4& modelToWorld, const RagdollSettings& settings = {});
        void Clear();

        // Animation -> physics: bodies on `model`, velocities from `prevModel` dt seconds earlier
        // (dt <= 0 = at rest). Both poses are model space with their own model-to-world.
        void SetFromPose(const ModelPose& model, const Mat4& modelToWorld, const ModelPose& prevModel,
                         const Mat4& prevModelToWorld, float dt);
        // Adds the same velocity to every body (a hit, a push).
        void AddVelocity(const Vec3& velocity);
        XpbdStepStats Step(float dt, const TriangleBvh* bvh) { return m_solver.Step(dt, bvh); }

        // Physics -> animation: `pose` (the animated local pose, one entry per bone) gets the bodies'
        // rotations and the pelvis position, seen from modelToWorld.
        void WritePose(const Mat4& modelToWorld, LocalPose& pose) const;

        RagdollGetUpFrame GetUpFrame() const;

        bool Built() const { return !m_bodies.empty(); }
        const std::vector<RagdollBody>& Bodies() const { return m_bodies; }
        const XpbdSolver& Solver() const { return m_solver; }
        XpbdSolver& Solver() { return m_solver; }

    private:
        const Skeleton* m_skeleton = nullptr;
        std::vector<RagdollBody> m_bodies;  // ascending bone index, so parents come first
        std::vector<int> m_bodyOfBone;      // per bone, -1 = none
        XpbdSolver m_solver;
        Vec3 m_pelvisForward{};             // bind-pose forward (toes) / model +Y in pelvis bone space
        Vec3 m_pelvisUp{};
        float m_modelForwardYaw = 0.0f;     // yaw of that forward in model space (0 = +Z, pi = -Z)
    };

    // Crossfade from a ragdoll pose to an animation: weight = smoothstep(elapsed / duration).
    class RagdollBlendOut
    {
    public:
        void Begin(const LocalPose& ragdollPose, float duration);
        // out = blend(ragdoll pose, animPose, weight) after advancing dt; returns the weight
        // (1 = done, out = animPose). Without Begin, out = animPose.
        float Apply(const LocalPose& animPose, float dt, LocalPose& out);
        bool Active() const { return m_elapsed < m_duration; }

    private:
        LocalPose m_from;
        float m_duration = 0.0f;
        float m_elapsed = 0.0f;
    };

    // Bone mapping, pose round trip, velocities, falling on the ground and on a BVH plate,
    // physics -> pose, get-up frame, blend out. Same format as RunXpbdSelfTest.
    std::string RunRagdollSelfTest();
}
