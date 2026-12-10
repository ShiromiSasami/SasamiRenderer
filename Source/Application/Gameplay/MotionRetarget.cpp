#include "Application/Gameplay/MotionRetarget.h"

#include "Renderer/Animation/ClipSampler.h"
#include "Renderer/Animation/PoseModelSpace.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <sstream>

namespace SasamiEngine::inline Application::Gameplay
{
    using namespace Renderer::Anim;

    namespace
    {
        struct NamePair
        {
            const char* source;
            const char* target;
        };

        // SOMA77 (Kimodo) -> VRoid. Neck2, Jaw, the eyes and the finger tips (SOMA "...End") have no partner.
        constexpr NamePair CENTER_JOINTS[] = {
            { "Hips", "J_Bip_C_Hips" }, { "Spine1", "J_Bip_C_Spine" }, { "Spine2", "J_Bip_C_Chest" },
            { "Chest", "J_Bip_C_UpperChest" }, { "Neck1", "J_Bip_C_Neck" }, { "Head", "J_Bip_C_Head" },
        };
        // Suffixes after "Left" / "Right" and "J_Bip_L_" / "J_Bip_R_". SOMA's finger 1 (index..pinky) is the
        // metacarpal, so its 2..4 go to VRoid's 1..3; the thumbs line up 1:1.
        constexpr NamePair SIDE_JOINTS[] = {
            { "Shoulder", "Shoulder" }, { "Arm", "UpperArm" }, { "ForeArm", "LowerArm" }, { "Hand", "Hand" },
            { "Leg", "UpperLeg" }, { "Shin", "LowerLeg" }, { "Foot", "Foot" }, { "ToeBase", "ToeBase" },
            { "HandThumb1", "Thumb1" }, { "HandThumb2", "Thumb2" }, { "HandThumb3", "Thumb3" },
            { "HandIndex2", "Index1" }, { "HandIndex3", "Index2" }, { "HandIndex4", "Index3" },
            { "HandMiddle2", "Middle1" }, { "HandMiddle3", "Middle2" }, { "HandMiddle4", "Middle3" },
            { "HandRing2", "Ring1" }, { "HandRing3", "Ring2" }, { "HandRing4", "Ring3" },
            { "HandPinky2", "Little1" }, { "HandPinky3", "Little2" }, { "HandPinky4", "Little3" },
        };

        int FindSourceBone(const Renderer::Skeleton& skeleton, const std::string& name)
        {
            for (uint32_t i = 0; i < skeleton.boneCount; ++i)
            {
                if (name == skeleton.boneName[i])
                {
                    return static_cast<int>(i);
                }
            }
            return -1;
        }

        int FindTargetNode(const std::vector<RetargetNode>& target, const std::string& name)
        {
            for (size_t i = 0; i < target.size(); ++i)
            {
                if (target[i].name == name)
                {
                    return static_cast<int>(i);
                }
            }
            return -1;
        }

        bool ValidParent(int parent, size_t count)
        {
            return parent >= 0 && static_cast<size_t>(parent) < count;
        }

        // The source faces +Z, the VRoid model -Z.
        Quat SourceToTarget()
        {
            return QuatFromYaw(ANIM_PI);
        }

        bool BuildMap(const Renderer::Skeleton& source, const std::vector<RetargetNode>& target,
                      const std::vector<int>& order, SomaVroidRetarget::Map& out, std::string& error)
        {
            out = SomaVroidRetarget::Map{};
            const size_t count = target.size();
            out.sourceOfNode.assign(count, -1);
            out.targetBind.assign(count, Mat4{});
            for (int n : order)
            {
                const Mat4 local = Mat4FromColumnMajor(target[n].local.data());
                const int parent = target[n].parent;
                out.targetBind[n] = ValidParent(parent, count) ? Mat4Mul(out.targetBind[parent], local) : local;
            }

            LocalPose bindLocal = MakeBindPose(source);
            ModelPose bindModel;
            LocalToModel(source, bindLocal, bindModel);
            out.sourceBindRotationInv.resize(bindModel.size());
            for (size_t i = 0; i < bindModel.size(); ++i)
            {
                out.sourceBindRotationInv[i] = QuatInverse(QuatFromRotationMat4(bindModel[i]));
            }

            auto link = [&](const std::string& sourceName, const std::string& targetName) {
                const int s = FindSourceBone(source, sourceName);
                const int t = FindTargetNode(target, targetName);
                if (s < 0 || t < 0)
                {
                    return;
                }
                out.sourceOfNode[t] = s;
                ++out.mappedCount;
            };
            for (const NamePair& pair : CENTER_JOINTS)
            {
                link(pair.source, pair.target);
            }
            for (const NamePair& pair : SIDE_JOINTS)
            {
                link(std::string("Left") + pair.source, std::string("J_Bip_L_") + pair.target);
                link(std::string("Right") + pair.source, std::string("J_Bip_R_") + pair.target);
            }

            out.sourceHips = FindSourceBone(source, "Hips");
            out.targetHips = FindTargetNode(target, "J_Bip_C_Hips");
            if (out.sourceHips < 0 || out.targetHips < 0)
            {
                error = out.sourceHips < 0 ? "source has no Hips joint" : "target has no J_Bip_C_Hips node";
                return false;
            }
            out.sourceHipsBind = Mat4Translation(bindModel[out.sourceHips]);
            const float targetHeight = Mat4Translation(out.targetBind[out.targetHips]).y;
            out.scale = out.sourceHipsBind.y > 1e-3f && targetHeight > 1e-3f ? targetHeight / out.sourceHipsBind.y : 1.0f;
            return true;
        }

        void RetargetPose(const SomaVroidRetarget::Map& map, const std::vector<RetargetNode>& target,
                          const std::vector<int>& order, const ModelPose& source, bool rootMotion,
                          std::vector<std::array<float, 16>>& outGlobals)
        {
            const size_t count = target.size();
            const Quat align = SourceToTarget();
            const Quat alignInv = QuatInverse(align);
            std::vector<Mat4> posed(count);
            for (int n : order)
            {
                const Mat4 local = Mat4FromColumnMajor(target[n].local.data());
                const int parent = target[n].parent;
                Mat4 global = ValidParent(parent, count) ? Mat4Mul(posed[parent], local) : local;

                const int s = map.sourceOfNode[n];
                if (s >= 0 && static_cast<size_t>(s) < source.size())
                {
                    // Model-space rotation the source adds to its rest pose, seen from the target's facing.
                    const Quat delta = QuatMul(QuatFromRotationMat4(source[s]), map.sourceBindRotationInv[s]);
                    const Quat turned = QuatMul(QuatMul(align, delta), alignInv);
                    const Transform bind = Mat4ToTransform(map.targetBind[n]);
                    Transform x;
                    x.r = QuatNormalize(QuatMul(turned, bind.r));
                    x.s = bind.s;
                    x.t = Mat4Translation(global);
                    if (n == map.targetHips && static_cast<size_t>(map.sourceHips) < source.size())
                    {
                        Vec3 move = Mat4Translation(source[map.sourceHips]) - map.sourceHipsBind;
                        if (!rootMotion)
                        {
                            move.x = 0.0f;
                            move.z = 0.0f;
                        }
                        x.t = Mat4Translation(map.targetBind[n]) + QuatRotate(align, move) * map.scale;
                    }
                    global = Mat4FromTransform(x);
                }
                posed[n] = global;
            }

            outGlobals.resize(count);
            for (size_t n = 0; n < count; ++n)
            {
                std::memcpy(outGlobals[n].data(), posed[n].m, sizeof(posed[n].m));
            }
        }
    }

    bool SomaVroidRetarget::Load(const std::string& bvhPath, std::vector<RetargetNode> target,
                                 std::vector<int> parentFirstOrder, std::string& error)
    {
        BvhImportSettings settings;
        settings.mirrorX = false;
        auto clip = std::make_unique<BvhClip>();
        if (!LoadBvhFile(bvhPath, settings, *clip, error))
        {
            return false;
        }
        if (parentFirstOrder.size() != target.size())
        {
            error = "parentFirstOrder does not list every target node";
            return false;
        }
        for (int n : parentFirstOrder)
        {
            if (!ValidParent(n, target.size()))
            {
                error = "parentFirstOrder has a bad node index";
                return false;
            }
        }
        Map map;
        if (!BuildMap(clip->skeleton, target, parentFirstOrder, map, error))
        {
            return false;
        }
        m_clip = std::move(clip);
        m_target = std::move(target);
        m_order = std::move(parentFirstOrder);
        m_map = std::move(map);
        return true;
    }

    float SomaVroidRetarget::Duration() const
    {
        return m_clip ? m_clip->animation.durationSec : 0.0f;
    }

    void SomaVroidRetarget::Evaluate(float timeSec, bool rootMotion, std::vector<std::array<float, 16>>& outGlobals) const
    {
        if (!m_clip)
        {
            outGlobals.clear();
            return;
        }
        LocalPose local = MakeBindPose(m_clip->skeleton);
        SampleClip(m_clip->animation, WrapClipTime(timeSec, m_clip->animation.durationSec, true), local);
        ModelPose model;
        LocalToModel(m_clip->skeleton, local, model);
        RetargetPose(m_map, m_target, m_order, model, rootMotion, outGlobals);
    }

    std::string RunMotionRetargetSelfTest()
    {
        int checks = 0;
        std::ostringstream fail;
        auto expect = [&](bool ok, const std::string& what) {
            ++checks;
            if (!ok && fail.tellp() == 0)
            {
                fail << what;
            }
        };
        auto near3 = [](const std::array<float, 16>& m, float x, float y, float z) {
            return std::fabs(m[12] - x) < 1e-4f && std::fabs(m[13] - y) < 1e-4f && std::fabs(m[14] - z) < 1e-4f;
        };

        // Source: right-handed, faces +Z, left arm along +X.
        auto source = std::make_unique<Renderer::Skeleton>();
        const char* sourceNames[] = { "Hips", "LeftArm", "LeftForeArm" };
        const int sourceParents[] = { -1, 0, 1 };
        const float sourceOffsets[][3] = { { 0.0f, 1.0f, 0.0f }, { 0.3f, 0.4f, 0.0f }, { 0.3f, 0.0f, 0.0f } };
        source->boneCount = 3;
        for (int i = 0; i < 3; ++i)
        {
            strncpy_s(source->boneName[i], sizeof(source->boneName[i]), sourceNames[i], _TRUNCATE);
            source->parentIndex[i] = sourceParents[i];
            for (int k = 0; k < 3; ++k)
            {
                source->bindLocalT[i][k] = sourceOffsets[i][k];
                source->bindLocalS[i][k] = 1.0f;
            }
            source->bindLocalR[i][0] = source->bindLocalR[i][1] = source->bindLocalR[i][2] = 0.0f;
            source->bindLocalR[i][3] = 1.0f;
        }

        // Target: faces -Z, left arm along -X, an unmapped hand at the end, hips 0.9 m (scale 0.9).
        std::vector<RetargetNode> target;
        std::vector<int> order;
        const char* targetNames[] = { "Root", "J_Bip_C_Hips", "J_Bip_L_UpperArm", "J_Bip_L_LowerArm", "J_Bip_L_Hand" };
        const float targetOffsets[][3] = {
            { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.9f, 0.0f }, { -0.3f, 0.36f, 0.0f }, { -0.27f, 0.0f, 0.0f }, { -0.25f, 0.0f, 0.0f },
        };
        for (int i = 0; i < 5; ++i)
        {
            RetargetNode node;
            node.name = targetNames[i];
            node.parent = i - 1;
            node.local[12] = targetOffsets[i][0];
            node.local[13] = targetOffsets[i][1];
            node.local[14] = targetOffsets[i][2];
            target.push_back(node);
            order.push_back(i);
        }

        SomaVroidRetarget::Map map;
        std::string error;
        expect(BuildMap(*source, target, order, map, error), "map build failed: " + error);
        expect(map.mappedCount == 3, "mappedCount=" + std::to_string(map.mappedCount) + " (want 3)");
        expect(std::fabs(map.scale - 0.9f) < 1e-5f, "scale=" + std::to_string(map.scale) + " (want 0.9)");

        LocalPose local = MakeBindPose(*source);
        ModelPose model;
        LocalToModel(*source, local, model);
        std::vector<std::array<float, 16>> globals;
        RetargetPose(map, target, order, model, true, globals);
        float restError = 0.0f;
        for (size_t n = 0; n < target.size(); ++n)
        {
            for (int k = 0; k < 16; ++k)
            {
                restError = (std::max)(restError, std::fabs(globals[n][k] - map.targetBind[n].m[k]));
            }
        }
        expect(restError < 1e-5f, "rest pose moved the target by " + std::to_string(restError));

        // Source upper arm turned -90 deg about +Z: +X (its left) now points down. The target's arm must point
        // down too, the unmapped hand following.
        local[1].r = QuatFromAxisAngle({ 0.0f, 0.0f, 1.0f }, -0.5f * ANIM_PI);
        LocalToModel(*source, local, model);
        RetargetPose(map, target, order, model, true, globals);
        expect(near3(globals[2], -0.3f, 1.26f, 0.0f), "upper arm moved");
        expect(near3(globals[3], -0.3f, 0.99f, 0.0f), "lower arm not below the shoulder");
        expect(near3(globals[4], -0.3f, 0.74f, 0.0f), "unmapped hand did not follow");

        // Hips forward (+Z for the source) and up: the target goes along its own forward (-Z), scaled 0.9.
        local[1].r = Quat{};
        local[0].t = { 0.2f, 1.1f, 0.5f };
        LocalToModel(*source, local, model);
        RetargetPose(map, target, order, model, true, globals);
        expect(near3(globals[1], -0.18f, 0.99f, -0.45f), "root motion hips misplaced");
        RetargetPose(map, target, order, model, false, globals);
        expect(near3(globals[1], 0.0f, 0.99f, 0.0f), "in-place hips kept horizontal travel");

        const std::vector<RetargetNode> noHips(target.begin(), target.begin() + 1);
        expect(!BuildMap(*source, noHips, { 0 }, map, error), "target without hips accepted");

        std::ostringstream out;
        if (fail.tellp() == 0)
        {
            out << "OK retarget selftest checks=" << checks;
        }
        else
        {
            out << "ERR retarget selftest checks=" << checks << " first failure: " << fail.str();
        }
        return out.str();
    }
}
