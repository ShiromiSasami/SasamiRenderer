#include "Gameplay/Ragdoll.h"

#include "Renderer/Animation/CharacterAnimator.h"
#include "Renderer/Animation/ClipSampler.h"
#include "Renderer/Animation/PoseBlend.h"
#include "Renderer/Animation/PoseModelSpace.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <iomanip>
#include <memory>
#include <sstream>

namespace SasamiEngine::inline Application::Gameplay
{
    using namespace Renderer::Anim;

    namespace
    {
        constexpr float DEG = ANIM_PI / 180.0f;

        struct PartShape
        {
            float radius;              // x hip width
            float extension;           // capsule length x hip width when there is no end bone
            float swingDeg;            // joint to the parent body
            float twistDeg;
        };

        // Indexed by RagdollPart. Proportions of an adult (hip width ~0.18 m): pelvis ~0.08 m, chest radius
        // ~0.11 m, thigh ~0.07 m, head 0.1 m; limits are the usual physics-asset cones, not anatomy.
        constexpr PartShape PART_SHAPES[] = {
            { 0.45f, 0.0f, 0.0f, 0.0f },     // Pelvis (root, no joint; across the hip joints)
            { 0.60f, 0.0f, 30.0f, 20.0f },   // Spine
            { 0.55f, 1.4f, 45.0f, 40.0f },   // Head
            { 0.40f, 0.0f, 80.0f, 25.0f },   // UpperLeg
            { 0.30f, 0.0f, 80.0f, 5.0f },    // LowerLeg
            { 0.25f, 1.0f, 35.0f, 15.0f },   // Foot
            { 0.30f, 0.0f, 85.0f, 45.0f },   // UpperArm
            { 0.25f, 0.0f, 80.0f, 10.0f },   // LowerArm
            { 0.22f, 1.0f, 50.0f, 20.0f },   // Hand
        };

        bool NameHas(const Skeleton& skeleton, int bone, std::initializer_list<const char*> fragments)
        {
            std::string name(skeleton.boneName[bone], strnlen(skeleton.boneName[bone], sizeof(skeleton.boneName[bone])));
            for (char& c : name)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            for (const char* fragment : fragments)
            {
                if (name.find(fragment) != std::string::npos)
                    return true;
            }
            return false;
        }

        int FindChild(const Skeleton& skeleton, int count, int parent, std::initializer_list<const char*> fragments)
        {
            for (int i = 0; i < count; ++i)
            {
                if (skeleton.parentIndex[i] == parent && NameHas(skeleton, i, fragments))
                    return i;
            }
            return -1;
        }

        bool IsAncestor(const Skeleton& skeleton, int ancestor, int bone)
        {
            for (int p = skeleton.parentIndex[bone], guard = 0; p >= 0 && guard < static_cast<int>(Skeleton::kMaxBones);
                 p = skeleton.parentIndex[p], ++guard)
            {
                if (p == ancestor)
                    return true;
            }
            return false;
        }

        Vec3 Perpendicular(const Vec3& axis)
        {
            const Vec3 other = std::fabs(axis.x) < 0.9f ? Vec3{ 1.0f, 0.0f, 0.0f } : Vec3{ 0.0f, 0.0f, 1.0f };
            return Normalize(Cross(axis, other), { 0.0f, 0.0f, 1.0f });
        }

        float CapsuleBottom(const XpbdBody& b)
        {
            return b.position.y - std::fabs(QuatRotate(b.rotation, { 0.0f, b.halfHeight, 0.0f }).y) - b.radius;
        }
    }

    const char* RagdollPartName(RagdollPart part)
    {
        static const char* NAMES[] = { "pelvis", "spine", "head", "upperLeg", "lowerLeg", "foot", "upperArm", "lowerArm", "hand" };
        return NAMES[static_cast<int>(part)];
    }

    void Ragdoll::Clear()
    {
        m_skeleton = nullptr;
        m_bodies.clear();
        m_bodyOfBone.clear();
        m_solver.Clear();
    }

    bool Ragdoll::Build(const Skeleton& skeleton, const Mat4& modelToWorld, const RagdollSettings& settings)
    {
        Clear();
        const int count = static_cast<int>(std::min<uint32_t>(skeleton.boneCount, Skeleton::kMaxBones));
        // Parents come before children (AnimPose.h); the ancestor walks here and in WritePose rely on it.
        for (int i = 0; i < count; ++i)
        {
            if (skeleton.parentIndex[i] >= i)
                return false;
        }

        // Same guesses as the animator's look-at and foot IK.
        CharacterAnimatorSettings guessed;
        CharacterAnimator::AutoConfigureHumanoid(skeleton, guessed);
        const std::vector<int>& look = guessed.lookAt.joints;   // head, [neck], [spine]
        const int head = guessed.lookAtEnabled && !look.empty() ? look.front() : -1;
        const int spine = look.size() >= 2 && NameHas(skeleton, look.back(), { "spine" }) ? look.back() : -1;
        const int neck = look.size() == 3 ? look[1] : -1;
        const int pelvis = guessed.footIkEnabled ? guessed.footIk.pelvis : -1;
        if (head < 0 || spine < 0 || pelvis < 0 || guessed.legs.size() < 2 ||
            !IsAncestor(skeleton, pelvis, spine) || !IsAncestor(skeleton, spine, head))
            return false;

        ModelPose model;
        LocalToModel(skeleton, MakeBindPose(skeleton), model);
        std::vector<Transform> world(static_cast<size_t>(count));
        for (int i = 0; i < count; ++i)
            world[i] = Mat4ToTransform(Mat4Mul(modelToWorld, model[i]));
        const float hipWidth = Length(world[guessed.legs[0].hip].t - world[guessed.legs[1].hip].t);
        if (hipWidth < 1e-4f)
            return false;

        // One capsule per spec; end < 0 = extended along the spec `along` (its parent segment).
        struct Spec
        {
            RagdollPart part;
            int bone;
            int end;
            int along;
            Vec3 p0{};
            Vec3 p1{};
        };
        std::vector<Spec> specs;
        specs.push_back({ RagdollPart::Pelvis, pelvis, spine, -1 });
        specs.push_back({ RagdollPart::Spine, spine, neck >= 0 ? neck : head, -1 });
        specs.push_back({ RagdollPart::Head, head, -1, 1 });
        for (size_t l = 0; l < 2; ++l)
        {
            const FootIkLeg& leg = guessed.legs[l];
            const int along = static_cast<int>(specs.size()) + 1;
            specs.push_back({ RagdollPart::UpperLeg, leg.hip, leg.knee, -1 });
            specs.push_back({ RagdollPart::LowerLeg, leg.knee, leg.ankle, -1 });
            specs.push_back({ RagdollPart::Foot, leg.ankle, FindChild(skeleton, count, leg.ankle, { "toe", "ball" }), along });
        }
        int arms = 0;
        for (int i = 0; i < count && arms < 2; ++i)
        {
            if (!NameHas(skeleton, i, { "arm" }) || NameHas(skeleton, i, { "forearm", "lowerarm" }))
                continue;
            const int fore = FindChild(skeleton, count, i, { "forearm", "lowerarm", "elbow" });
            const int hand = fore >= 0 ? FindChild(skeleton, count, fore, { "hand", "wrist" }) : -1;
            if (hand < 0)
                continue;
            const int along = static_cast<int>(specs.size()) + 1;
            specs.push_back({ RagdollPart::UpperArm, i, fore, -1 });
            specs.push_back({ RagdollPart::LowerArm, fore, hand, -1 });
            specs.push_back({ RagdollPart::Hand, hand, -1, along });
            ++arms;
        }
        // Earlier specs are always the parents' segments, so `along` is filled before it is read.
        for (Spec& s : specs)
        {
            s.p0 = world[s.bone].t;
            if (s.part == RagdollPart::Pelvis)
            {
                // Hip joint to hip joint, not pelvis bone to spine: that span can be a few cm (VRoid 5 cm),
                // and a pelvis that light under ~4 kg thighs and the chest leaves the XPBD joints open.
                s.p0 = world[guessed.legs[0].hip].t;
                s.p1 = world[guessed.legs[1].hip].t;
            }
            else if (s.end >= 0)
                s.p1 = world[s.end].t;
            else
            {
                const Spec& a = specs[s.along];
                s.p1 = s.p0 + Normalize(a.p1 - a.p0, { 0.0f, 1.0f, 0.0f }) * (PART_SHAPES[static_cast<int>(s.part)].extension * hipWidth);
            }
        }
        std::sort(specs.begin(), specs.end(), [](const Spec& a, const Spec& b) { return a.bone < b.bone; });
        for (size_t i = 1; i < specs.size(); ++i)
        {
            if (specs[i].bone == specs[i - 1].bone)
                return false;
        }
        if (specs.front().part != RagdollPart::Pelvis)
            return false;

        m_skeleton = &skeleton;
        m_bodyOfBone.assign(static_cast<size_t>(count), -1);
        m_solver.SetSettings(settings.solver);
        for (const Spec& s : specs)
        {
            const Vec3 axis = s.p1 - s.p0;
            const float length = Length(axis);
            if (length < 1e-4f)
            {
                Clear();
                return false;
            }
            const float radius = std::min(PART_SHAPES[static_cast<int>(s.part)].radius * hipWidth, 0.5f * length);
            const float halfHeight = 0.5f * length - radius;
            const Quat boneRot = world[s.bone].r;
            const Quat local = QuatFromTo({ 0.0f, 1.0f, 0.0f }, QuatRotate(QuatInverse(boneRot), axis));
            const Quat bodyRot = QuatNormalize(QuatMul(boneRot, local));
            const Vec3 center = (s.p0 + s.p1) * 0.5f;
            const float volume = ANIM_PI * radius * radius * (2.0f * halfHeight + 4.0f / 3.0f * radius);
            const float mass = std::max(settings.density * volume, 1e-3f);
            m_solver.AddBody(center, bodyRot, 1.0f / mass, CapsuleInvInertia(mass, radius, halfHeight), radius, halfHeight);

            RagdollBody body;
            body.part = s.part;
            body.bone = s.bone;
            body.boneInBody = QuatInverse(local);
            body.boneOffset = QuatRotate(QuatInverse(bodyRot), world[s.bone].t - center);
            for (int p = skeleton.parentIndex[s.bone]; p >= 0 && body.parentBody < 0; p = skeleton.parentIndex[p])
                body.parentBody = m_bodyOfBone[p];
            if (body.parentBody < 0 && s.part != RagdollPart::Pelvis)
            {
                Clear();
                return false;
            }
            m_bodyOfBone[s.bone] = static_cast<int>(m_bodies.size());
            m_bodies.push_back(body);
        }
        for (size_t k = 1; k < m_bodies.size(); ++k)
        {
            const RagdollBody& body = m_bodies[k];
            const Vec3 axis = QuatRotate(m_solver.Bodies()[k].rotation, { 0.0f, 1.0f, 0.0f });
            const PartShape& shape = PART_SHAPES[static_cast<int>(body.part)];
            m_solver.AddJoint(static_cast<uint32_t>(body.parentBody), static_cast<uint32_t>(k), world[body.bone].t, axis,
                              Perpendicular(axis), shape.swingDeg * DEG, shape.twistDeg * DEG);
        }

        // Forward is where the toes point (Mixamo faces model +Z, VRoid -Z); model +Z without toe bones.
        const Vec3 modelUp = Normalize(Mat4TransformVector(modelToWorld, { 0.0f, 1.0f, 0.0f }));
        Vec3 toes{};
        for (const Spec& s : specs)
        {
            if (s.part == RagdollPart::Foot && s.end >= 0)
                toes = toes + (world[s.end].t - world[s.bone].t);
        }
        toes = toes - modelUp * Dot(toes, modelUp);
        const Vec3 forward = Length(toes) > 1e-4f ? Normalize(toes)
                                                  : Normalize(Mat4TransformVector(modelToWorld, { 0.0f, 0.0f, 1.0f }));
        // The same toes in model space: the root yaw that turns this forward to a heading.
        Vec3 modelToes{};
        for (const Spec& s : specs)
        {
            if (s.part == RagdollPart::Foot && s.end >= 0)
                modelToes = modelToes + (Mat4Translation(model[s.end]) - Mat4Translation(model[s.bone]));
        }
        m_modelForwardYaw = modelToes.x * modelToes.x + modelToes.z * modelToes.z > 1e-8f ? std::atan2(modelToes.x, modelToes.z) : 0.0f;
        const Quat pelvisInv = QuatInverse(world[pelvis].r);
        m_pelvisForward = QuatRotate(pelvisInv, forward);
        m_pelvisUp = QuatRotate(pelvisInv, modelUp);
        return true;
    }

    void Ragdoll::SetFromPose(const ModelPose& model, const Mat4& modelToWorld, const ModelPose& prevModel,
                              const Mat4& prevModelToWorld, float dt)
    {
        const auto place = [](const RagdollBody& body, const Mat4& toWorld, const Mat4& boneModel, Vec3& outPos, Quat& outRot) {
            const Transform w = Mat4ToTransform(Mat4Mul(toWorld, boneModel));
            outRot = QuatNormalize(QuatMul(w.r, QuatInverse(body.boneInBody)));
            outPos = w.t - QuatRotate(outRot, body.boneOffset);
        };
        const bool moving = dt > 0.0f && prevModel.size() >= m_bodyOfBone.size();
        std::vector<XpbdBody>& bodies = m_solver.Bodies();
        for (size_t k = 0; k < m_bodies.size() && static_cast<size_t>(m_bodies[k].bone) < model.size(); ++k)
        {
            XpbdBody& b = bodies[k];
            place(m_bodies[k], modelToWorld, model[m_bodies[k].bone], b.position, b.rotation);
            b.prevPosition = b.position;
            b.prevRotation = b.rotation;
            b.contact = false;
            b.velocity = {};
            b.angularVelocity = {};
            if (moving)
            {
                Vec3 prevPos;
                Quat prevRot;
                place(m_bodies[k], prevModelToWorld, prevModel[m_bodies[k].bone], prevPos, prevRot);
                b.velocity = (b.position - prevPos) * (1.0f / dt);
                b.angularVelocity = QuatToScaledAngleAxis(QuatAbs(QuatMul(b.rotation, QuatInverse(prevRot)))) * (1.0f / dt);
            }
        }
    }

    void Ragdoll::AddVelocity(const Vec3& velocity)
    {
        for (XpbdBody& b : m_solver.Bodies())
            b.velocity += velocity;
    }

    void Ragdoll::WritePose(const Mat4& modelToWorld, LocalPose& pose) const
    {
        if (!m_skeleton || pose.size() < m_bodyOfBone.size())
            return;
        const int count = static_cast<int>(m_bodyOfBone.size());
        const Mat4 worldToModel = Mat4InverseAffine(modelToWorld);
        const std::vector<XpbdBody>& bodies = m_solver.Bodies();
        ModelPose model(static_cast<size_t>(count));
        for (int i = 0; i < count; ++i)
        {
            const int parent = m_skeleton->parentIndex[i];
            model[i] = parent >= 0 ? Mat4Mul(model[parent], Mat4FromTransform(pose[i])) : Mat4FromTransform(pose[i]);
            const int k = m_bodyOfBone[i];
            if (k < 0)
                continue;
            // Keep the bone's world scale (and its FK position, except the pelvis), take the body's rotation.
            Transform w = Mat4ToTransform(Mat4Mul(modelToWorld, model[i]));
            w.r = QuatNormalize(QuatMul(bodies[k].rotation, m_bodies[k].boneInBody));
            if (k == 0)
                w.t = bodies[k].position + QuatRotate(bodies[k].rotation, m_bodies[k].boneOffset);
            model[i] = Mat4Mul(worldToModel, Mat4FromTransform(w));
        }
        LocalPose local;
        ModelToLocal(*m_skeleton, model, local);
        std::copy(local.begin(), local.begin() + count, pose.begin());
    }

    RagdollGetUpFrame Ragdoll::GetUpFrame() const
    {
        RagdollGetUpFrame frame;
        if (m_bodies.empty())
            return frame;
        const std::vector<XpbdBody>& bodies = m_solver.Bodies();
        const XpbdBody& pelvis = bodies.front();
        const Quat boneRot = QuatMul(pelvis.rotation, m_bodies.front().boneInBody);
        const Vec3 forward = QuatRotate(boneRot, m_pelvisForward);
        const Vec3 up = QuatRotate(boneRot, m_pelvisUp);
        frame.faceUp = forward.y > 0.0f;
        // Lying: the body axis is about horizontal; upright (or nearly): face the belly's way.
        Vec3 heading = frame.faceUp ? -up : up;
        if (heading.x * heading.x + heading.z * heading.z < 0.25f)
            heading = forward;
        frame.yaw = std::atan2(heading.x, heading.z);
        frame.rootYaw = WrapAngle(frame.yaw - m_modelForwardYaw);
        const Vec3 bone = pelvis.position + QuatRotate(pelvis.rotation, m_bodies.front().boneOffset);
        float bottom = CapsuleBottom(pelvis);
        for (const XpbdBody& b : bodies)
            bottom = std::min(bottom, CapsuleBottom(b));
        frame.position = { bone.x, bottom, bone.z };
        return frame;
    }

    void RagdollBlendOut::Begin(const LocalPose& ragdollPose, float duration)
    {
        m_from = ragdollPose;
        m_duration = std::max(duration, 0.0f);
        m_elapsed = 0.0f;
    }

    float RagdollBlendOut::Apply(const LocalPose& animPose, float dt, LocalPose& out)
    {
        m_elapsed = std::min(m_elapsed + std::max(dt, 0.0f), m_duration);
        const float u = m_duration > 0.0f ? m_elapsed / m_duration : 1.0f;
        const float weight = u * u * (3.0f - 2.0f * u);
        if (weight >= 1.0f || m_from.size() != animPose.size())
        {
            m_elapsed = m_duration;   // done: a later Apply does not resume from m_from
            out = animPose;
            return 1.0f;
        }
        BlendPoses(m_from, animPose, weight, out);
        return weight;
    }

    // ---- selftest ---------------------------------------------------------------------------------
    namespace
    {
        class Report
        {
        public:
            void Check(const std::string& name, bool pass, const std::string& detail)
            {
                ++m_total;
                if (pass) ++m_passed;
                m_text << (pass ? "ok " : "FAIL ") << name << " " << detail << "\n";
            }
            std::string Finish()
            {
                std::ostringstream out;
                out << "ragdoll selftest: " << m_passed << "/" << m_total << " passed\n" << m_text.str();
                return out.str();
            }
        private:
            std::ostringstream m_text;
            int m_passed = 0;
            int m_total = 0;
        };

        std::string F(const char* label, double value)
        {
            std::ostringstream s;
            s << label << "=" << std::fixed << std::setprecision(4) << value;
            return s.str();
        }

        // Mixamo-named humanoid in a T-pose, hips 1 m up, facing +Z (22 bones, identity bind rotations).
        std::unique_ptr<Skeleton> MakeTestSkeleton()
        {
            struct Def { const char* name; int parent; Vec3 t; };
            const Def defs[] = {
                { "mixamorig:Hips", -1, { 0.0f, 1.0f, 0.0f } },
                { "mixamorig:Spine", 0, { 0.0f, 0.1f, 0.0f } },
                { "mixamorig:Spine1", 1, { 0.0f, 0.1f, 0.0f } },
                { "mixamorig:Spine2", 2, { 0.0f, 0.1f, 0.0f } },
                { "mixamorig:Neck", 3, { 0.0f, 0.15f, 0.0f } },
                { "mixamorig:Head", 4, { 0.0f, 0.1f, 0.0f } },
                { "mixamorig:LeftShoulder", 3, { 0.05f, 0.1f, 0.0f } },
                { "mixamorig:LeftArm", 6, { 0.1f, 0.0f, 0.0f } },
                { "mixamorig:LeftForeArm", 7, { 0.28f, 0.0f, 0.0f } },
                { "mixamorig:LeftHand", 8, { 0.25f, 0.0f, 0.0f } },
                { "mixamorig:RightShoulder", 3, { -0.05f, 0.1f, 0.0f } },
                { "mixamorig:RightArm", 10, { -0.1f, 0.0f, 0.0f } },
                { "mixamorig:RightForeArm", 11, { -0.28f, 0.0f, 0.0f } },
                { "mixamorig:RightHand", 12, { -0.25f, 0.0f, 0.0f } },
                { "mixamorig:LeftUpLeg", 0, { 0.09f, -0.05f, 0.0f } },
                { "mixamorig:LeftLeg", 14, { 0.0f, -0.42f, 0.0f } },
                { "mixamorig:LeftFoot", 15, { 0.0f, -0.42f, 0.0f } },
                { "mixamorig:LeftToeBase", 16, { 0.0f, -0.05f, 0.12f } },
                { "mixamorig:RightUpLeg", 0, { -0.09f, -0.05f, 0.0f } },
                { "mixamorig:RightLeg", 18, { 0.0f, -0.42f, 0.0f } },
                { "mixamorig:RightFoot", 19, { 0.0f, -0.42f, 0.0f } },
                { "mixamorig:RightToeBase", 20, { 0.0f, -0.05f, 0.12f } },
            };
            auto skeleton = std::make_unique<Skeleton>();
            std::memset(skeleton.get(), 0, sizeof(Skeleton));
            skeleton->boneCount = static_cast<uint32_t>(std::size(defs));
            for (uint32_t i = 0; i < skeleton->boneCount; ++i)
            {
                strncpy_s(skeleton->boneName[i], defs[i].name, _TRUNCATE);
                skeleton->parentIndex[i] = defs[i].parent;
                skeleton->bindLocalT[i][0] = defs[i].t.x;
                skeleton->bindLocalT[i][1] = defs[i].t.y;
                skeleton->bindLocalT[i][2] = defs[i].t.z;
                skeleton->bindLocalR[i][3] = 1.0f;
                skeleton->bindLocalS[i][0] = skeleton->bindLocalS[i][1] = skeleton->bindLocalS[i][2] = 1.0f;
            }
            return skeleton;
        }

        Mat4 Place(const Vec3& t, const Quat& r, float s)
        {
            Transform x;
            x.t = t;
            x.r = r;
            x.s = { s, s, s };
            return Mat4FromTransform(x);
        }

        float AngleBetween(const Quat& a, const Quat& b)
        {
            return 2.0f * std::acos(std::min(1.0f, std::fabs(QuatDot(QuatNormalize(a), QuatNormalize(b)))));
        }

        float MaxPoseDiff(const LocalPose& a, const LocalPose& b)
        {
            float worst = 0.0f;
            for (size_t i = 0; i < a.size() && i < b.size(); ++i)
                worst = std::max({ worst, Length(a[i].t - b[i].t), AngleBetween(a[i].r, b[i].r) });
            return worst;
        }

        struct DropResult
        {
            float minBottom = 1e9f;
            uint32_t contacts = 0;
            float maxSpeed = 0.0f;
            XpbdStepStats last;
        };

        DropResult Drop(Ragdoll& ragdoll, int frames, const TriangleBvh* bvh)
        {
            DropResult r;
            for (int f = 0; f < frames; ++f)
            {
                r.last = ragdoll.Step(1.0f / 60.0f, bvh);
                r.contacts += r.last.contacts;
                for (const XpbdBody& b : ragdoll.Solver().Bodies())
                    r.minBottom = std::min(r.minBottom, CapsuleBottom(b));
            }
            for (const XpbdBody& b : ragdoll.Solver().Bodies())
                r.maxSpeed = std::max(r.maxSpeed, Length(b.velocity));
            return r;
        }
    }

    std::string RunRagdollSelfTest()
    {
        Report report;
        const std::unique_ptr<Skeleton> skeleton = MakeTestSkeleton();
        const int count = static_cast<int>(skeleton->boneCount);
        const LocalPose bind = MakeBindPose(*skeleton);

        // Bone mapping: 15 bodies, the right parts on the right bones, arms under the spine body.
        {
            Ragdoll ragdoll;
            const bool built = ragdoll.Build(*skeleton, Mat4{});
            std::string parts;
            bool partsOk = built && ragdoll.Bodies().size() == 15 && ragdoll.Solver().Joints().size() == 14;
            const auto expect = [&](int bone, RagdollPart part, int parentBone) {
                const std::vector<RagdollBody>& bodies = ragdoll.Bodies();
                const auto it = std::find_if(bodies.begin(), bodies.end(), [&](const RagdollBody& b) { return b.bone == bone; });
                const bool ok = it != bodies.end() && it->part == part &&
                    (parentBone < 0 ? it->parentBody < 0 : it->parentBody >= 0 && bodies[it->parentBody].bone == parentBone);
                partsOk &= ok;
                if (!ok)
                    parts += std::string(" bad=") + skeleton->boneName[bone];
            };
            if (built)
            {
                expect(0, RagdollPart::Pelvis, -1);
                expect(3, RagdollPart::Spine, 0);
                expect(5, RagdollPart::Head, 3);
                expect(7, RagdollPart::UpperArm, 3);
                expect(8, RagdollPart::LowerArm, 7);
                expect(13, RagdollPart::Hand, 12);
                expect(14, RagdollPart::UpperLeg, 0);
                expect(19, RagdollPart::LowerLeg, 18);
                expect(16, RagdollPart::Foot, 15);
            }
            report.Check("map", partsOk, "bodies=" + std::to_string(ragdoll.Bodies().size()) + " joints=" +
                std::to_string(ragdoll.Solver().Joints().size()) + parts);

            // A skeleton without legs is not a humanoid.
            std::unique_ptr<Skeleton> legless = MakeTestSkeleton();
            legless->boneCount = 14;
            Ragdoll noLegs;
            // Nor one with a parent after its child (a loop or a bad index otherwise walks past the bones).
            std::unique_ptr<Skeleton> unordered = MakeTestSkeleton();
            unordered->parentIndex[1] = 5;
            Ragdoll noOrder;
            report.Check("map_reject", !noLegs.Build(*legless, Mat4{}) && !noLegs.Built() &&
                !noOrder.Build(*unordered, Mat4{}) && !noOrder.Built(), "no legs / parent after child -> false");
        }

        // Animated pose -> bodies -> pose gives the same local pose back (yawed, moved, scaled 1.5).
        LocalPose animated = bind;
        animated[0].t = { 0.1f, 0.9f, -0.2f };
        animated[0].r = QuatFromAxisAngle({ 0.0f, 0.0f, 1.0f }, 0.3f);
        animated[2].r = QuatFromAxisAngle({ 0.0f, 0.0f, 1.0f }, 0.2f);
        animated[8].r = QuatFromAxisAngle({ 0.0f, 1.0f, 0.0f }, 0.8f);
        animated[15].r = QuatFromAxisAngle({ 1.0f, 0.0f, 0.0f }, 0.5f);
        animated[6].r = QuatFromAxisAngle({ 0.0f, 0.0f, 1.0f }, -0.2f);
        ModelPose animatedModel;
        LocalToModel(*skeleton, animated, animatedModel);
        {
            const Mat4 toWorld = Place({ 1.0f, 0.0f, 2.0f }, QuatFromYaw(0.7f), 1.5f);
            Ragdoll ragdoll;
            ragdoll.Build(*skeleton, toWorld);
            ragdoll.SetFromPose(animatedModel, toWorld, animatedModel, toWorld, 0.0f);
            LocalPose back = animated;
            ragdoll.WritePose(toWorld, back);
            const float diff = MaxPoseDiff(back, animated);
            report.Check("roundtrip", ragdoll.Built() && diff < 1e-4f, F("maxDiff", diff));
        }

        // Velocities: the pose moved 5 cm along +z in 0.05 s, then turned 0.1 rad about +y.
        {
            const float dt = 0.05f;
            Ragdoll ragdoll;
            ragdoll.Build(*skeleton, Mat4{});
            ragdoll.SetFromPose(animatedModel, Mat4{}, animatedModel, Place({ 0.0f, 0.0f, -0.05f }, Quat{}, 1.0f), dt);
            float linErr = 0.0f;
            for (const XpbdBody& b : ragdoll.Solver().Bodies())
                linErr = std::max({ linErr, Length(b.velocity - Vec3{ 0.0f, 0.0f, 1.0f }), Length(b.angularVelocity) });
            ragdoll.SetFromPose(animatedModel, Mat4{}, animatedModel, Place({}, QuatFromYaw(-0.1f), 1.0f), dt);
            float angErr = 0.0f;
            for (const XpbdBody& b : ragdoll.Solver().Bodies())
                angErr = std::max(angErr, Length(b.angularVelocity - Vec3{ 0.0f, 2.0f, 0.0f }));
            report.Check("velocity", linErr < 1e-3f && angErr < 1e-2f, F("linErr", linErr) + " " + F("angErr", angErr));
        }

        // Dropped from 0.5 m and pushed forward: it falls over onto the ground without sinking in,
        // the joints stay closed and within their limits, and it comes to rest.
        Ragdoll fallen;
        const Mat4 fallenToWorld = Place({ 0.0f, 0.5f, 0.0f }, Quat{}, 1.0f);
        {
            fallen.Build(*skeleton, fallenToWorld);
            ModelPose bindModel;
            LocalToModel(*skeleton, bind, bindModel);
            fallen.SetFromPose(bindModel, fallenToWorld, bindModel, fallenToWorld, 0.0f);
            fallen.AddVelocity({ 0.0f, 0.0f, 1.5f });
            const DropResult r = Drop(fallen, 240, nullptr);
            const float pelvisY = fallen.Solver().Bodies()[0].position.y;
            report.Check("fall_ground", r.minBottom > -0.01f && r.contacts > 0 && r.last.maxJointError < 0.01f &&
                r.last.maxLimitExcess < 2.0f * DEG && pelvisY < 0.4f && r.maxSpeed < 0.3f,
                F("minBottom", r.minBottom) + " " + F("jointError", r.last.maxJointError) + " " +
                F("limitExcessDeg", r.last.maxLimitExcess / DEG) + " " + F("pelvisY", pelvisY) + " " + F("maxSpeed", r.maxSpeed));
        }

        // Hips -> chest bone only 5 cm, as on VRoid (Hips -> Spine): the pelvis body still spans the hip
        // joints, so it is not a few grams under the legs and chest and the joints stay closed on landing.
        {
            const auto shortCopy = std::make_unique<Skeleton>(*skeleton);
            Skeleton& shortSkeleton = *shortCopy;
            const float spineY[4] = { 0.02f, 0.02f, 0.01f, 0.4f };   // Spine, Spine1, Spine2, Neck
            for (int i = 0; i < 4; ++i)
                shortSkeleton.bindLocalT[1 + i][1] = spineY[i];
            const Mat4 toWorld = Place({ 0.0f, 1.0f, 0.0f }, Quat{}, 1.0f);
            Ragdoll ragdoll;
            const bool built = ragdoll.Build(shortSkeleton, toWorld);
            ModelPose shortModel;
            LocalToModel(shortSkeleton, MakeBindPose(shortSkeleton), shortModel);
            DropResult r;
            float pelvisMass = 0.0f;
            if (built)
            {
                ragdoll.SetFromPose(shortModel, toWorld, shortModel, toWorld, 0.0f);
                pelvisMass = 1.0f / ragdoll.Solver().Bodies()[0].invMass;
                r = Drop(ragdoll, 240, nullptr);
            }
            report.Check("short_pelvis", built && pelvisMass > 0.5f && r.last.maxJointError < 0.01f &&
                r.last.maxLimitExcess < 2.0f * DEG && r.maxSpeed < 0.3f,
                F("pelvisMass", pelvisMass) + " " + F("jointError", r.last.maxJointError) + " " +
                F("limitExcessDeg", r.last.maxLimitExcess / DEG) + " " + F("maxSpeed", r.maxSpeed));
        }

        // Physics -> pose: every body bone takes its body's rotation, the pelvis its position, and the
        // bone lengths stay those of the skeleton.
        {
            LocalPose pose = bind;
            fallen.WritePose(fallenToWorld, pose);
            ModelPose model;
            LocalToModel(*skeleton, pose, model);
            float rotErr = 0.0f;
            const std::vector<XpbdBody>& bodies = fallen.Solver().Bodies();
            for (size_t k = 0; k < fallen.Bodies().size(); ++k)
            {
                const RagdollBody& rb = fallen.Bodies()[k];
                const Transform w = Mat4ToTransform(Mat4Mul(fallenToWorld, model[rb.bone]));
                rotErr = std::max(rotErr, AngleBetween(w.r, QuatMul(bodies[k].rotation, rb.boneInBody)));
            }
            const Vec3 pelvisBone = bodies[0].position + QuatRotate(bodies[0].rotation, fallen.Bodies()[0].boneOffset);
            const float posErr = Length(Mat4TransformPoint(fallenToWorld, Mat4Translation(model[0])) - pelvisBone);
            float lengthErr = 0.0f;
            for (int i = 1; i < count; ++i)
            {
                const float length = Length(Mat4Translation(model[i]) - Mat4Translation(model[skeleton->parentIndex[i]]));
                lengthErr = std::max(lengthErr, std::fabs(length - Length(bind[i].t)));
            }
            report.Check("pose_from_bodies", rotErr < 1e-3f && posErr < 1e-4f && lengthErr < 1e-4f,
                F("rotErr", rotErr) + " " + F("posErr", posErr) + " " + F("lengthErr", lengthErr));
        }

        // Falling onto a BVH plate at y = 0.3 (ground far below): it rests on the plate. The plate is wide
        // enough that no limb hangs over its rim (an open rim has no side face to push against).
        {
            std::vector<CollisionTriangle> tris;
            tris.push_back({ { -5.0f, 0.3f, -5.0f }, { -5.0f, 0.3f, 5.0f }, { 5.0f, 0.3f, 5.0f } });
            tris.push_back({ { -5.0f, 0.3f, -5.0f }, { 5.0f, 0.3f, 5.0f }, { 5.0f, 0.3f, -5.0f } });
            TriangleBvh bvh;
            bvh.Build(tris);
            RagdollSettings settings;
            settings.solver.groundY = -10.0f;
            const Mat4 toWorld = Place({ 0.0f, 0.8f, 0.0f }, Quat{}, 1.0f);
            Ragdoll ragdoll;
            ragdoll.Build(*skeleton, toWorld, settings);
            ModelPose bindModel;
            LocalToModel(*skeleton, bind, bindModel);
            ragdoll.SetFromPose(bindModel, toWorld, bindModel, toWorld, 0.0f);
            ragdoll.AddVelocity({ 1.0f, 0.0f, 0.0f });
            const DropResult r = Drop(ragdoll, 180, &bvh);
            report.Check("fall_bvh", r.minBottom > 0.29f && r.contacts > 0 && r.last.maxJointError < 0.01f,
                F("minBottomAbovePlate", r.minBottom - 0.3f) + " contacts=" + std::to_string(r.contacts) + " " +
                F("jointError", r.last.maxJointError));
        }

        // Get-up frame of a body lying face up / face down (belly turned to +Y / -Y, then yawed 0.5 rad):
        // it stands facing the feet when face up and the head when face down. Done for the +Z skeleton
        // and a copy whose toes point -Z (VRoid faces -Z): the belly is the way the toes point.
        {
            const auto backward = std::make_unique<Skeleton>(*skeleton);
            backward->bindLocalT[17][2] = backward->bindLocalT[21][2] = -0.12f;   // toes
            bool ok = true;
            std::string detail;
            for (const float facing : { 1.0f, -1.0f })
            {
                const Skeleton& facingSkeleton = facing > 0.0f ? *skeleton : *backward;
                ModelPose bindModel;
                LocalToModel(facingSkeleton, MakeBindPose(facingSkeleton), bindModel);
                for (const bool up : { true, false })
                {
                    const Quat lie = QuatMul(QuatFromYaw(0.5f), QuatFromTo({ 0.0f, 0.0f, facing }, { 0.0f, up ? 1.0f : -1.0f, 0.0f }));
                    const Mat4 toWorld = Place({ 3.0f, 0.2f, -1.0f }, lie, 1.0f);
                    Ragdoll ragdoll;
                    ragdoll.Build(facingSkeleton, Mat4{});
                    ragdoll.SetFromPose(bindModel, toWorld, bindModel, toWorld, 0.0f);
                    const RagdollGetUpFrame frame = ragdoll.GetUpFrame();
                    const Vec3 headward = QuatRotate(lie, { 0.0f, 1.0f, 0.0f });
                    const Vec3 heading = up ? -headward : headward;
                    const float yaw = std::atan2(heading.x, heading.z);
                    const Vec3 hips = Mat4TransformPoint(toWorld, { 0.0f, 1.0f, 0.0f });
                    // The root turned by rootYaw makes the model's own forward (toes) point along yaw.
                    const Vec3 rootFacing = QuatRotate(QuatFromYaw(frame.rootYaw), { 0.0f, 0.0f, facing });
                    const float rootErr = WrapAngle(std::atan2(rootFacing.x, rootFacing.z) - yaw);
                    const bool pass = ragdoll.Built() && frame.faceUp == up && std::fabs(WrapAngle(frame.yaw - yaw)) < 1e-3f &&
                        std::fabs(rootErr) < 1e-3f &&
                        std::fabs(frame.position.x - hips.x) < 1e-4f && std::fabs(frame.position.z - hips.z) < 1e-4f;
                    ok &= pass;
                    detail += std::string(facing > 0.0f ? " +z" : " -z") + (up ? "up:" : "down:") + " faceUp=" +
                              std::to_string(frame.faceUp ? 1 : 0) + " " + F("yawErr", WrapAngle(frame.yaw - yaw)) + " " + F("rootErr", rootErr);
                }
            }
            report.Check("getup_frame", ok, detail.substr(1));
        }

        // Blend out over 0.5 s: half way the weight is 0.5 (smoothstep), at the end the pose is the animation.
        {
            RagdollBlendOut blend;
            blend.Begin(bind, 0.5f);
            LocalPose out;
            const float half = blend.Apply(animated, 0.25f, out);
            LocalPose expected;
            BlendPoses(bind, animated, 0.5f, expected);
            const float halfDiff = MaxPoseDiff(out, expected);
            const float end = blend.Apply(animated, 0.25f, out);
            const float endDiff = MaxPoseDiff(out, animated);
            // A pose of another bone count ends the blend at once, for good.
            RagdollBlendOut other;
            other.Begin(bind, 0.5f);
            const LocalPose shorter(bind.begin(), bind.begin() + 5);
            const bool otherDone = other.Apply(shorter, 0.0f, out) == 1.0f && !other.Active() &&
                other.Apply(bind, 0.1f, out) == 1.0f;
            report.Check("blend_out", std::fabs(half - 0.5f) < 1e-5f && halfDiff < 1e-5f && end == 1.0f && endDiff == 0.0f &&
                !blend.Active() && otherDone, F("half", half) + " " + F("halfDiff", halfDiff) + " " + F("end", end) +
                " otherCount=" + (otherDone ? "done" : "resumed"));
        }

        return report.Finish();
    }
}
