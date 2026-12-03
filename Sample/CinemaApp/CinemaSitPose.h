#pragma once

#include "GltfSkinRig.h"
#include "SkinPoseBaker.h"

#include <string>
#include <vector>

namespace SasamiEngine::Application
{
    // Seated pose for a humanoid rig with VRoid / VRM bone names (J_Bip_L_UpperLeg ...) whose
    // bind pose is a T-pose facing -Z with +Y up. Angles in degrees.
    struct SitPoseParams
    {
        float hipFlex = 90.0f;      // thighs forward
        float kneeFlex = 90.0f;     // shins back down
        float armDown = 72.0f;      // upper arms from horizontal toward the body
        float armForward = 0.0f;    // upper arms swung forward about the vertical, before armDown
        float forearmWrap = 0.0f;   // forearms turned inward about the vertical (around the shins)
        float elbowFlex = 55.0f;    // forearms forward onto the thighs
        float spineLean = 6.0f;     // upper body forward
        float headTilt = -4.0f;     // head up (negative) / down (positive)

        // Sitting on the ground hugging the knees (taiiku-zuwari): thighs up at ~50 deg, feet in front
        // of the hips, upper body leaning in, arms around the shins. Values by eye.
        static SitPoseParams HugKnees()
        {
            SitPoseParams p;
            p.hipFlex = 140.0f;
            p.kneeFlex = 104.0f;
            // Arm angles from a small search that puts both hands just in front of the shins.
            p.armForward = 50.0f;
            p.armDown = 80.0f;
            p.elbowFlex = 0.0f;
            p.forearmWrap = 50.0f;
            p.spineLean = 22.0f;
            p.headTilt = -12.0f;
            return p;
        }
    };

    // Returns false (with the missing bone in error) when a required bone is not in the rig.
    bool BuildSitPose(const GltfSkinRig& rig, const SitPoseParams& params,
                      std::vector<JointRotation>& outRotations, std::string& error);
}
