#pragma once

#include "Loader/GltfSkinRig.h"
#include "Gameplay/SkinPoseBaker.h"

#include <string>
#include <vector>

namespace SasamiEngine::inline Application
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

    // Periodic idle motion on top of the seated pose: breathing (upper chest up, neck back down to hold
    // the gaze, shoulders up) and a sway of the VRoid hair chains (HairJoint-*), each joint lagging its
    // parent. Every period is the loop length over a whole number of cycles near the target, so the
    // motion at time 0 and at loopSeconds is the same. Angles in degrees; 0 turns that part off.
    struct IdleMotionParams
    {
        float breathDeg = 2.0f;        // upper chest lift at full inhale
        float breathSeconds = 4.0f;    // target period (15 breaths a minute)
        float hairDeg = 4.0f;          // per hair joint; a chain of n joints bends up to n times this
        float hairSeconds = 6.0f;      // target period of the main sway (a faster one is added at ~2.5 s)
    };

    int IdleCyclesPerLoop(float loopSeconds, float targetSeconds);

    // Appends the idle rotations at `time` (seconds within the loop). Bones the rig lacks are skipped.
    void AppendIdleRotations(const GltfSkinRig& rig, const IdleMotionParams& params, float time, float loopSeconds,
                             std::vector<JointRotation>& outRotations);
}
