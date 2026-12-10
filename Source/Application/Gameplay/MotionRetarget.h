#pragma once

#include "Renderer/Animation/AnimPose.h"
#include "Renderer/Animation/BvhLoader.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application::Gameplay
{
    // One node of the target rig (e.g. a glTF skin's node tree), translation in local[12..14]: the
    // GltfRigNode::local layout (row vectors, row-major), which is the same float order as Anim::Mat4.
    struct RetargetNode
    {
        std::string name;
        int parent = -1;
        std::array<float, 16> local{ 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
    };

    // Plays a Kimodo SOMA77 BVH clip on a VRoid rig (J_Bip_* names). The clip is read with mirrorX = false,
    // so it stays in the file's right-handed frame, like the glTF rig. Both rest poses are T-poses; the
    // source faces +Z, the VRoid model -Z, so the source is turned 180 degrees about +Y. Per mapped joint the
    // model-space rotation the source adds to its rest pose is put on the target's rest rotation (delta of
    // global rotations, as in Blender / Rokoko style retargeting of matching T-poses); unmapped target nodes
    // keep their rest local transform. The hips position follows the source hips scaled by the ratio of the
    // rest hip heights. No IK: feet can slide or sink where the proportions differ.
    class SomaVroidRetarget
    {
    public:
        struct Map
        {
            std::vector<int> sourceOfNode;               // per target node: source bone index or -1
            std::vector<Renderer::Anim::Mat4> targetBind; // rest global matrix per target node
            std::vector<Renderer::Anim::Quat> sourceBindRotationInv;   // per source bone
            int sourceHips = -1;
            int targetHips = -1;
            Renderer::Anim::Vec3 sourceHipsBind{};
            float scale = 1.0f;                          // target rest hip height / source rest hip height
            size_t mappedCount = 0;
        };

        // parentFirstOrder lists every target node index with parents before children. Fails on a bad
        // file or when either side has no hips joint; the previous clip is kept then.
        bool Load(const std::string& bvhPath, std::vector<RetargetNode> target, std::vector<int> parentFirstOrder,
                  std::string& error);
        bool IsLoaded() const { return m_clip != nullptr; }

        // Model-space matrix per target node (RetargetNode::local layout) at timeSec (wrapped into the clip).
        // rootMotion = false drops the hips' horizontal travel.
        void Evaluate(float timeSec, bool rootMotion, std::vector<std::array<float, 16>>& outGlobals) const;

        uint32_t FrameCount() const { return m_clip ? m_clip->frameCount : 0; }
        float FrameTime() const { return m_clip ? m_clip->frameTime : 0.0f; }
        float Duration() const;
        size_t MappedCount() const { return m_map.mappedCount; }
        float Scale() const { return m_map.scale; }

    private:
        std::unique_ptr<Renderer::Anim::BvhClip> m_clip;
        std::vector<RetargetNode> m_target;
        std::vector<int> m_order;
        Map m_map;
    };

    // Synthetic three-joint arm on both sides: rest maps to rest, a lowered arm and moved hips land where
    // expected. "OK retarget selftest checks=N" or "ERR ... first failure: ...", like `anim.bvh selftest`.
    std::string RunMotionRetargetSelfTest();
}
