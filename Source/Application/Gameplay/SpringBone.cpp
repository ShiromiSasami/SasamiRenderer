#include "Gameplay/SpringBone.h"

#include <iomanip>
#include <sstream>

namespace SasamiEngine::inline Application::Gameplay
{
    using namespace Renderer::Anim;

    namespace
    {
        // UniVRM 0.x gives a leaf joint a virtual tail this far along the parent-to-joint direction.
        constexpr float VIRTUAL_TAIL_LENGTH = 0.07f;
        // Parameters for chains found by name (between the AvatarSample_D hair and skirt values).
        constexpr float NAME_STIFFNESS = 0.5f;
        constexpr float NAME_DRAG = 0.4f;
        constexpr float NAME_HIT_RADIUS = 0.02f;

        bool IsSpringName(const std::string& name)
        {
            return name.rfind("HairJoint", 0) == 0 || name.rfind("J_Sec_", 0) == 0;
        }

        bool ValidNode(int node, size_t count)
        {
            return node >= 0 && static_cast<size_t>(node) < count;
        }

        // Turns the 3x3 part of `m` by `q`, keeping its translation.
        void RotateBasis(Mat4& m, const Quat& q)
        {
            for (int col = 0; col < 3; ++col) {
                const Vec3 c = QuatRotate(q, Mat4Column(m, col));
                m.m[col * 4 + 0] = c.x;
                m.m[col * 4 + 1] = c.y;
                m.m[col * 4 + 2] = c.z;
            }
        }
    }

    SpringBoneSetup BuildSpringBoneSetupFromNames(const std::vector<std::string>& names, const std::vector<int>& parents)
    {
        SpringBoneGroup group;
        group.stiffness = NAME_STIFFNESS;
        group.drag = NAME_DRAG;
        group.hitRadius = NAME_HIT_RADIUS;
        for (size_t i = 0; i < names.size() && i < parents.size(); ++i) {
            const int parent = parents[i];
            if (IsSpringName(names[i]) && !(ValidNode(parent, names.size()) && IsSpringName(names[parent]))) {
                group.roots.push_back(static_cast<int>(i));
            }
        }
        SpringBoneSetup setup;
        if (!group.roots.empty()) {
            setup.groups.push_back(std::move(group));
        }
        return setup;
    }

    void SpringBoneSolver::Init(const SpringBoneSetup& setup, const std::vector<int>& parents,
                                const std::vector<Mat4>& restWorld)
    {
        m_setup = setup;
        m_parents = parents;
        m_joints.clear();
        const size_t count = parents.size();
        m_jointOfNode.assign(count, -1);
        m_moved.assign(count, 0);
        if (restWorld.size() != count) {
            m_order.clear();
            return;
        }

        // Parent-first order that survives bad parent links (a cycle ends the walk).
        m_order.clear();
        m_order.reserve(count);
        std::vector<char> done(count, 0);
        std::vector<int> chain;
        for (size_t start = 0; start < count; ++start) {
            chain.clear();
            int n = static_cast<int>(start);
            while (ValidNode(n, count) && !done[n] && chain.size() <= count) {
                chain.push_back(n);
                n = parents[n];
            }
            for (size_t i = chain.size(); i-- > 0;) {
                if (!done[chain[i]]) {
                    done[chain[i]] = 1;
                    m_order.push_back(chain[i]);
                }
            }
        }

        std::vector<std::vector<int>> children(count);
        for (size_t i = 0; i < count; ++i) {
            if (ValidNode(parents[i], count)) {
                children[parents[i]].push_back(static_cast<int>(i));
            }
        }

        std::vector<int> stack;
        std::vector<char> visited(count, 0);   // not m_jointOfNode: skipped (degenerate) nodes in a cycle must stop too
        for (size_t g = 0; g < m_setup.groups.size(); ++g) {
            for (int root : m_setup.groups[g].roots) {
                if (!ValidNode(root, count)) {
                    continue;
                }
                stack.assign(1, root);
                while (!stack.empty()) {
                    const int n = stack.back();
                    stack.pop_back();
                    if (visited[n]) {
                        continue;   // already claimed by an earlier group (or a cycle)
                    }
                    visited[n] = 1;
                    for (int c : children[n]) {
                        stack.push_back(c);
                    }

                    const Mat4 inv = Mat4InverseAffine(restWorld[n]);
                    const Vec3 head = Mat4Translation(restWorld[n]);
                    Vec3 tailWorld;
                    if (!children[n].empty()) {
                        tailWorld = Mat4Translation(restWorld[children[n].front()]);
                    } else {
                        const Vec3 parentPos = ValidNode(parents[n], count) ? Mat4Translation(restWorld[parents[n]]) : head;
                        tailWorld = head + Normalize(head - parentPos, { 0.0f, -1.0f, 0.0f }) * VIRTUAL_TAIL_LENGTH;
                    }
                    Joint joint;
                    joint.node = n;
                    joint.group = static_cast<int>(g);
                    joint.localTail = Mat4TransformPoint(inv, tailWorld);
                    if (LengthSq(joint.localTail) < 1e-10f) {
                        continue;   // tail on the head: no direction to follow
                    }
                    m_jointOfNode[n] = static_cast<int>(m_joints.size());
                    m_joints.push_back(joint);
                }
            }
        }
        Reset(restWorld);
        m_resetCount = 0;
    }

    void SpringBoneSolver::Reset(const std::vector<Mat4>& world)
    {
        if (world.size() != m_parents.size()) {
            return;
        }
        for (Joint& joint : m_joints) {
            joint.curTail = Mat4TransformPoint(world[joint.node], joint.localTail);
            joint.prevTail = joint.curTail;
        }
        m_accumulator = 0.0f;
        ++m_resetCount;
    }

    size_t SpringBoneSolver::SphereCount() const
    {
        size_t n = 0;
        for (const SpringBoneColliderGroup& group : m_setup.colliderGroups) {
            n += group.spheres.size();
        }
        return n;
    }

    void SpringBoneSolver::Update(std::vector<Mat4>& world, float dt)
    {
        if (m_joints.empty() || world.size() != m_parents.size()) {
            return;
        }
        m_anim = world;

        for (const Joint& joint : m_joints) {
            if (Length(joint.curTail - Mat4TransformPoint(world[joint.node], joint.localTail)) > TELEPORT_DISTANCE) {
                Reset(world);
                dt = 0.0f;
                break;
            }
        }

        int steps = 0;
        if (dt > 0.0f) {
            m_accumulator += dt;
            if (m_accumulator >= static_cast<float>(MAX_STEPS + 1) * STEP) {
                steps = MAX_STEPS;     // checked before the cast: a huge dt (speed 1e12) would overflow int
                m_accumulator = 0.0f;
            } else {
                steps = static_cast<int>(m_accumulator / STEP);
                m_accumulator -= static_cast<float>(steps) * STEP;
            }
        }

        if (steps == 0) {
            Pass(world, m_anim, false);
            return;
        }
        for (int s = 0; s < steps; ++s) {
            if (s > 0) {
                world = m_anim;
            }
            Pass(world, m_anim, true);
        }
    }

    void SpringBoneSolver::Pass(std::vector<Mat4>& world, const std::vector<Mat4>& animWorld, bool simulate)
    {
        const size_t count = world.size();
        std::fill(m_moved.begin(), m_moved.end(), 0);
        for (int n : m_order) {
            const int parent = m_parents[n];
            if (ValidNode(parent, count) && m_moved[parent]) {
                const Mat4 local = Mat4Mul(Mat4InverseAffine(animWorld[parent]), animWorld[n]);
                world[n] = Mat4Mul(world[parent], local);
                m_moved[n] = 1;
            }
            const int j = m_jointOfNode[n];
            if (j < 0) {
                continue;
            }

            Joint& joint = m_joints[j];
            const SpringBoneGroup& group = m_setup.groups[joint.group];
            const Vec3 head = Mat4Translation(world[n]);
            const Vec3 restBone = Mat4TransformVector(world[n], joint.localTail);
            const float length = Length(restBone);
            const Vec3 restDir = Normalize(restBone, { 0.0f, -1.0f, 0.0f });

            Vec3 next = joint.curTail;
            if (simulate) {
                next = joint.curTail + (joint.curTail - joint.prevTail) * (1.0f - group.drag)
                    + restDir * (group.stiffness * STEP) + group.gravityDir * (group.gravityPower * STEP);
                if (externalVelocity) {
                    next += externalVelocity(joint.curTail) * STEP;
                }
            }
            next = head + Normalize(next - head, restDir) * length;

            if (simulate) {
                for (int cg : group.colliderGroups) {
                    if (cg < 0 || static_cast<size_t>(cg) >= m_setup.colliderGroups.size()) {
                        continue;
                    }
                    const SpringBoneColliderGroup& colliders = m_setup.colliderGroups[cg];
                    if (!ValidNode(colliders.node, count)) {
                        continue;
                    }
                    for (const SpringBoneSphere& sphere : colliders.spheres) {
                        const Vec3 center = Mat4TransformPoint(animWorld[colliders.node], sphere.offset);
                        const float reach = group.hitRadius + sphere.radius;
                        const Vec3 d = next - center;
                        if (LengthSq(d) <= reach * reach) {
                            const Vec3 pushed = center + Normalize(d, restDir) * reach;
                            next = head + Normalize(pushed - head, restDir) * length;
                        }
                    }
                }
                joint.prevTail = joint.curTail;
                joint.curTail = next;
            }

            RotateBasis(world[n], QuatFromTo(restBone, next - head));
            m_moved[n] = 1;
        }
    }

    namespace
    {
        constexpr float FRAME_DT = 1.0f / 60.0f;

        class SpringReport
        {
        public:
            SpringReport() { m_out << std::fixed << std::setprecision(6); }

            void Check(const char* name, bool ok, const std::string& detail = std::string())
            {
                ++m_total;
                m_passed += ok ? 1 : 0;
                m_out << (ok ? "ok " : "FAIL ") << name;
                if (!detail.empty()) {
                    m_out << ' ' << detail;
                }
                m_out << '\n';
            }

            void CheckBelow(const char* name, float value, float limit)
            {
                std::ostringstream detail;
                detail << std::fixed << std::setprecision(6) << "value=" << value << " limit=" << limit;
                Check(name, std::isfinite(value) && value < limit, detail.str());
            }

            std::string Finish()
            {
                m_out << "springbone selftest: " << m_passed << "/" << m_total << " passed\n";
                return m_out.str();
            }

        private:
            std::ostringstream m_out;
            int m_passed = 0;
            int m_total = 0;
        };

        float Vec3Dist(const Vec3& a, const Vec3& b)
        {
            return Length(a - b);
        }

        // Three nodes hanging straight down from a root at (x, 2, 0): root, joint at y 1.5, its child at y 1.
        std::vector<Mat4> SpringChainPose(float x)
        {
            std::vector<Mat4> world(3);
            for (int i = 0; i < 3; ++i) {
                world[i].m[12] = x;
                world[i].m[13] = 2.0f - 0.5f * static_cast<float>(i);
            }
            return world;
        }

        void CheckSpringBones(SpringReport& report)
        {
            const std::vector<int> parents{ -1, 0, 1 };
            SpringBoneSetup setup;
            setup.groups.resize(1);
            setup.groups[0].roots = { 1 };
            setup.groups[0].stiffness = 1.0f;
            setup.groups[0].drag = 0.4f;
            setup.groups[0].hitRadius = 0.02f;

            SpringBoneSolver solver;
            solver.Init(setup, parents, SpringChainPose(0.0f));
            report.Check("springbone.joint_count", solver.JointCount() == 2, "joints=" + std::to_string(solver.JointCount()));

            // The root slides +x for 10 frames: the chain keeps its length and its tip trails behind.
            std::vector<Mat4> world;
            float maxLengthErr = 0.0f;
            float lag = 0.0f;
            for (int f = 1; f <= 10; ++f) {
                world = SpringChainPose(0.05f * static_cast<float>(f));
                solver.Update(world, FRAME_DT);
                maxLengthErr = (std::max)(maxLengthErr,
                    std::fabs(Vec3Dist(Mat4Translation(world[2]), Mat4Translation(world[1])) - 0.5f));
                lag = Mat4Translation(world[1]).x - Mat4Translation(world[2]).x;
            }
            report.CheckBelow("springbone.keeps_bone_length", maxLengthErr, 1e-4f);
            {
                std::ostringstream detail;
                detail << std::fixed << std::setprecision(6) << "lag=" << lag;
                report.Check("springbone.tip_trails_motion", lag > 0.01f, detail.str());
            }

            // Held still, the chain swings back to the animated pose.
            for (int f = 0; f < 600; ++f) {
                world = SpringChainPose(0.5f);
                solver.Update(world, FRAME_DT);
            }
            report.CheckBelow("springbone.returns_to_rest",
                Vec3Dist(Mat4Translation(world[2]), Mat4Translation(SpringChainPose(0.5f)[2])), 1e-3f);

            // dt <= 0 re-applies the tails without moving them.
            {
                std::vector<Mat4> a = SpringChainPose(0.6f);
                solver.Update(a, 0.0f);
                std::vector<Mat4> b = SpringChainPose(0.6f);
                solver.Update(b, 0.0f);
                report.CheckBelow("springbone.zero_dt_is_still", Vec3Dist(Mat4Translation(a[2]), Mat4Translation(b[2])), 1e-7f);
            }

            // One 1/30 s update equals two 1/60 s updates on the same pose (fixed substeps).
            {
                SpringBoneSolver whole;
                SpringBoneSolver split;
                whole.Init(setup, parents, SpringChainPose(0.0f));
                split.Init(setup, parents, SpringChainPose(0.0f));
                float maxDiff = 0.0f;
                for (int f = 1; f <= 20; ++f) {
                    const float x = 0.3f * std::sin(0.3f * static_cast<float>(f));
                    std::vector<Mat4> a = SpringChainPose(x);
                    whole.Update(a, 2.0f * FRAME_DT);
                    std::vector<Mat4> b = SpringChainPose(x);
                    split.Update(b, FRAME_DT);
                    b = SpringChainPose(x);
                    split.Update(b, FRAME_DT);
                    maxDiff = (std::max)(maxDiff, Vec3Dist(Mat4Translation(a[2]), Mat4Translation(b[2])));
                }
                report.CheckBelow("springbone.substep_split", maxDiff, 1e-5f);
            }

            // A sphere on the root over the rest tip pushes the tip out to radius + hitRadius.
            {
                SpringBoneSetup withSphere = setup;
                withSphere.colliderGroups.push_back({ 0, { { { 0.1f, -1.0f, 0.0f }, 0.1f } } });
                withSphere.groups[0].colliderGroups = { 0 };
                SpringBoneSolver collide;
                collide.Init(withSphere, parents, SpringChainPose(0.0f));
                float minGap = 1.0f;
                for (int f = 0; f < 120; ++f) {
                    world = SpringChainPose(0.0f);
                    collide.Update(world, FRAME_DT);
                    const float d = Vec3Dist(Mat4Translation(world[2]), { 0.1f, 1.0f, 0.0f }) - 0.12f;
                    minGap = (std::min)(minGap, d);
                }
                std::ostringstream detail;
                detail << std::fixed << std::setprecision(6) << "minGap=" << minGap;
                // Putting the tail back at bone length after the push can leave it a hair inside (as in VRM).
                report.Check("springbone.stays_outside_sphere", minGap > -1e-3f, detail.str());
            }

            // A 5 m jump resets the tails onto the pose instead of whipping the chain.
            {
                const int before = solver.ResetCount();
                world = SpringChainPose(5.5f);
                solver.Update(world, FRAME_DT);
                const float err = Vec3Dist(Mat4Translation(world[2]), Mat4Translation(SpringChainPose(5.5f)[2]));
                std::ostringstream detail;
                detail << std::fixed << std::setprecision(6) << "resets=" << (solver.ResetCount() - before) << " err=" << err;
                report.Check("springbone.teleport_resets", solver.ResetCount() == before + 1 && err < 1e-4f, detail.str());
            }

            // A huge dt (cinema.motion speed 1e12) runs MAX_STEPS steps; a parent cycle of nodes on one spot ends Init.
            {
                world = SpringChainPose(5.5f);
                solver.Update(world, 1e10f);
                const Vec3 tip = Mat4Translation(world[2]);
                const bool finite = std::isfinite(tip.x) && std::isfinite(tip.y) && std::isfinite(tip.z);
                SpringBoneSetup cycle;
                cycle.groups.resize(1);
                cycle.groups[0].roots = { 0 };
                SpringBoneSolver looped;
                looped.Init(cycle, { 1, 0 }, std::vector<Mat4>(2));
                report.Check("springbone.huge_dt_and_cycle", finite && looped.JointCount() == 0);
            }

            // Name fallback: HairJoint / J_Sec_ chains start where the parent is not one.
            {
                const std::vector<std::string> names{ "Head", "HairJoint-a", "HairJoint-b", "J_Sec_L_Bust1", "J_Sec_L_Bust2" };
                const std::vector<int> nameParents{ -1, 0, 1, 0, 3 };
                const SpringBoneSetup found = BuildSpringBoneSetupFromNames(names, nameParents);
                const bool ok = found.groups.size() == 1 && found.groups[0].roots == std::vector<int>{ 1, 3 };
                report.Check("springbone.name_roots", ok);
            }
        }
    }

    std::string RunSpringBoneSelfTest()
    {
        SpringReport report;
        CheckSpringBones(report);
        return report.Finish();
    }
}
