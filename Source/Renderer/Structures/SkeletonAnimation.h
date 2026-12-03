#pragma once
#include <string>
#include <vector>

namespace SasamiEngine::Renderer
{
    // Single keyframe for one component (translation xyz, rotation xyzw, or scale xyz)
    struct AnimKeyframe
    {
        float time;
        float value[4]; // xyz for T/S; xyzw quaternion for R
    };

    struct BoneTrack
    {
        std::vector<AnimKeyframe> translation; // xyz
        std::vector<AnimKeyframe> rotation;    // quaternion xyzw
        std::vector<AnimKeyframe> scale;       // xyz
    };

    struct SkeletonAnimation
    {
        std::string           name;
        float                 durationSec = 0.0f;
        std::vector<BoneTrack> boneTracks; // one entry per bone (indexed by bone index)
    };
}

// Same reason as the Foundation headers: the directive sits on
// SasamiEngine so that anything nested under it finds these names by enclosing-namespace lookup.
namespace SasamiEngine { using namespace Renderer; }
