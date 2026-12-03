#pragma once
#include <cstdint>

namespace SasamiEngine::Renderer
{
    struct Skeleton
    {
        // 256 since 2026-11-15 (VRoid avatars have 139 joints). Bone indices are uint8 in the skinned
        // vertex, so 256 is also the ceiling. Every shader BoneCB / u_boneMatrices array has this length.
        static constexpr uint32_t kMaxBones = 256;

        uint32_t boneCount = 0;
        int32_t  parentIndex[kMaxBones];           // -1 = root
        float    inverseBindPose[kMaxBones][16];   // column-major float4x4
        char     boneName[kMaxBones][64];

        // Bind-pose local TRS per bone, used as the fallback value for animation
        // channels the current clip doesn't drive (e.g. a bone with only a
        // rotation track keeps its bind-pose translation instead of snapping to 0).
        float    bindLocalT[kMaxBones][3];         // translation
        float    bindLocalR[kMaxBones][4];         // quaternion (x,y,z,w)
        float    bindLocalS[kMaxBones][3];         // scale
    };
}

// Same reason as the Foundation headers: the directive sits on
// SasamiEngine so that anything nested under it finds these names by enclosing-namespace lookup.
namespace SasamiEngine { using namespace Renderer; }
