#include "CinemaSitPose.h"

#include <array>

namespace SasamiEngine::Application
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
}
