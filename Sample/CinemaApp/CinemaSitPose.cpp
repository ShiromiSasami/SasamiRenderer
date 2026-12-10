#include "CinemaSitPose.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace SasamiEngine::inline Application
{
    namespace
    {
        constexpr float DEG_TO_RAD = 3.14159265358979f / 180.0f;

        void PushRotation(std::vector<JointRotation>& out, int node, float x, float y, float z, float angleDeg)
        {
            JointRotation r;
            r.node = node;
            r.axis[0] = x;
            r.axis[1] = y;
            r.axis[2] = z;
            r.angleRad = angleDeg * DEG_TO_RAD;
            out.push_back(r);
        }
    }

    bool BuildSitPose(const GltfSkinRig& rig, const SitPoseParams& params,
                      std::vector<JointRotation>& outRotations, std::string& error)
    {
        const char* names[] = {
            "J_Bip_C_Spine", "J_Bip_C_Head",
            "J_Bip_L_UpperLeg", "J_Bip_R_UpperLeg", "J_Bip_L_LowerLeg", "J_Bip_R_LowerLeg",
            "J_Bip_L_UpperArm", "J_Bip_R_UpperArm", "J_Bip_L_LowerArm", "J_Bip_R_LowerArm",
        };
        int idx[10];
        for (int i = 0; i < 10; ++i)
        {
            idx[i] = rig.FindNode(names[i]);
            if (idx[i] < 0)
            {
                error = std::string("missing bone ") + names[i];
                return false;
            }
        }
        const int spine = idx[0], head = idx[1];
        const int upperLeg[2] = { idx[2], idx[3] };
        const int lowerLeg[2] = { idx[4], idx[5] };
        const int upperArm[2] = { idx[6], idx[7] };
        const int lowerArm[2] = { idx[8], idx[9] };

        std::vector<std::array<float, 16>> bind;
        ComputePosedGlobals(rig, {}, bind);

        outRotations.clear();
        PushRotation(outRotations, spine, 1.0f, 0.0f, 0.0f, -params.spineLean);
        PushRotation(outRotations, head, 1.0f, 0.0f, 0.0f, -params.headTilt);
        for (int side = 0; side < 2; ++side)
        {
            PushRotation(outRotations, upperLeg[side], 1.0f, 0.0f, 0.0f, params.hipFlex);
            PushRotation(outRotations, lowerLeg[side], 1.0f, 0.0f, 0.0f, -params.kneeFlex);

            const float dx = bind[lowerArm[side]][12] - bind[upperArm[side]][12];
            const float sign = dx < 0.0f ? 1.0f : -1.0f;
            // Mirrored per side: rotations about Y and Z flip sign between the left and right arm.
            PushRotation(outRotations, upperArm[side], 0.0f, 1.0f, 0.0f, -sign * params.armForward);
            PushRotation(outRotations, upperArm[side], 0.0f, 0.0f, 1.0f, sign * params.armDown);
            PushRotation(outRotations, lowerArm[side], 1.0f, 0.0f, 0.0f, params.elbowFlex);
            PushRotation(outRotations, lowerArm[side], 0.0f, 1.0f, 0.0f, -sign * params.forearmWrap);
        }
        return true;
    }

    int IdleCyclesPerLoop(float loopSeconds, float targetSeconds)
    {
        if (!(loopSeconds > 0.0f) || !(targetSeconds > 0.0f))
        {
            return 1;
        }
        return (std::max)(1, static_cast<int>(std::lround(loopSeconds / targetSeconds)));
    }

    void AppendIdleRotations(const GltfSkinRig& rig, const IdleMotionParams& params, float time, float loopSeconds,
                             std::vector<JointRotation>& outRotations)
    {
        if (!(loopSeconds > 0.0f))
        {
            return;
        }
        constexpr float TWO_PI = 6.28318530718f;
        const float phase = TWO_PI * time / loopSeconds;   // one turn per loop

        if (params.breathDeg != 0.0f)
        {
            // 0 at full exhale, 1 at full inhale.
            const float inhale = 0.5f - 0.5f * std::cos(phase * IdleCyclesPerLoop(loopSeconds, params.breathSeconds));
            const float lift = params.breathDeg * inhale;
            const int upperChest = rig.FindNode("J_Bip_C_UpperChest");
            const int neck = rig.FindNode("J_Bip_C_Neck");
            // +X turns the upper body back (BuildSitPose leans it forward with -spineLean).
            if (upperChest >= 0)
            {
                PushRotation(outRotations, upperChest, 1.0f, 0.0f, 0.0f, lift);
            }
            if (neck >= 0)
            {
                PushRotation(outRotations, neck, 1.0f, 0.0f, 0.0f, -lift);
            }
            for (const char* name : { "J_Bip_L_Shoulder", "J_Bip_R_Shoulder" })
            {
                const int shoulder = rig.FindNode(name);
                if (shoulder < 0)
                {
                    continue;
                }
                // Same mirroring as the upper arms in BuildSitPose, from the side the arm hangs off.
                float outward = 0.0f;
                for (size_t n = 0; n < rig.nodes.size(); ++n)
                {
                    if (rig.nodes[n].parent == shoulder)
                    {
                        outward = rig.nodes[n].local[12];
                        break;
                    }
                }
                const float sign = outward < 0.0f ? 1.0f : -1.0f;
                PushRotation(outRotations, shoulder, 0.0f, 0.0f, 1.0f, -sign * 0.6f * lift);
            }
        }

        if (params.hairDeg != 0.0f)
        {
            const float slow = phase * IdleCyclesPerLoop(loopSeconds, params.hairSeconds);
            const float fast = phase * IdleCyclesPerLoop(loopSeconds, params.hairSeconds * 0.42f);
            const auto isHair = [&](int node) {
                return node >= 0 && static_cast<size_t>(node) < rig.nodes.size()
                    && rig.nodes[node].name.rfind("HairJoint-", 0) == 0;
            };
            for (int n = 0; n < static_cast<int>(rig.nodes.size()); ++n)
            {
                if (!isHair(n))
                {
                    continue;
                }
                // Depth along the strand and its root; bounded in case the parents form a cycle.
                int depth = 0;
                int root = n;
                while (isHair(rig.nodes[root].parent) && depth < 64)
                {
                    root = rig.nodes[root].parent;
                    ++depth;
                }
                // Neighbouring strands move together but not in step; tips lag the roots.
                const float strand = 0.8f * (static_cast<float>(root) * 0.618034f
                                             - std::floor(static_cast<float>(root) * 0.618034f));
                const float lag = 0.5f * static_cast<float>(depth);
                const float pitch = 0.7f * std::sin(slow - lag - strand) + 0.3f * std::sin(fast - 2.0f * lag - 1.7f * strand);
                const float roll = 0.5f * std::sin(slow - lag - strand + 1.3f);
                PushRotation(outRotations, n, 1.0f, 0.0f, 0.0f, params.hairDeg * pitch);
                PushRotation(outRotations, n, 0.0f, 0.0f, 1.0f, params.hairDeg * roll);
            }
        }
    }
}
